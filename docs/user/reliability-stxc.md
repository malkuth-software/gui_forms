# STXC rules

STXC (Standard Technical eXtended C++) is the rule set GUI.Forms and STXlib are checked against:
the C++ house style ([Style guide](../dev/style.md)) unchanged, plus rules taken one by one from
published standards ([STXC and published standards](reliability-stxc-standards)). A Windows Forms
application gets memory safety from the CLR's bounds checks, type-checked casts and garbage
collector; GUI.Forms is C++ and gets the corresponding properties from these rules. A rule a tool
can decide is a check that fails the change; a rule that needs one human look per site has a
detector, and each site it finds carries a recorded verdict. What no tool decides is an
auxiliary principle.

## Kinds of proof

The background of the **Enforced by** cell shows how a rule is held. Proved and tested have the
meanings of [GUI.Forms evidence](reliability-evidence).

| Kind | Meaning |
|---|---|
| <span class="proof-compiler">Compiler</span> | The build fails: a `-Werror` flag, a static assertion or a Clang plugin pass. |
| <span class="proof-gate">Gate</span> | A checker fails the change in CI. Many carry a shrink-only allowance of the sites that existed when the check began: a new site fails, and a fixed site must leave the allowance. |
| <span class="proof-verdict">Verdict</span> | A detector fails on a site that has no recorded verdict; each verdict is a person's review of that site. |
| <span class="proof-tested">Tested</span> | Tests or sanitizer runs: evidence on the paths that ran. |
| <span class="proof-proved">Proved</span> | A deduction, a model check or a generator that checks every access, relative to stated premises. |
| <span class="proof-review">Review</span> | No tool decides it ([auxiliary principles](#auxiliary-principles)). |

**Label** is the short name other pages and the checkers' own messages use. **HS** names the
section of the house style that states the same rule.

## Memory and lifetime

| Label | Rule | What it prevents | Enforced by | HS |
|---|---|---|---|---|
| | No `std::string_view` or `std::span` is bound or assigned to a temporary. | A view read after its storage is freed. | <span class="proof-compiler">`-Werror=dangling-gsl`, `-Werror=dangling-assignment-gsl`</span> | 1 |
| | A function that returns a borrow of an argument deletes its rvalue overload; an accessor that returns a view of a member is `const&`-qualified and deletes its `&&` overload. | A borrow of a temporary that ends with the statement, as in `make_buffer().parts()`. | <span class="proof-gate">`check_lifetime_rules.py`, `check_member_views.py`</span> | 1 |
| | A loop over a member container never changes that container, directly or through the class's own non-const methods. A loop by position that rereads the size is the form for a list that grows while it is walked. | Iterators left dangling when the container reallocates. | <span class="proof-gate">`check_iteration_appends.py`</span> | 1 |
| | A reference held across a call that can reallocate or release (`reserve`, `resize`, `push_back`, `erase` and similar) is guarded, or carries a review. | Use after reallocation or release with no local guard. | <span class="proof-verdict">`code_integrity_checker/check.py`</span> | 1 |
| E3 | A `new` hands its result straight to an owner. | Leaks and double releases. | <span class="proof-verdict">`check_stxc_smells.py`, raw new</span> | 1 |
| E1 | Every function in a call-graph cycle names the limit constant it relies on and its stack per level (`// recursion-bound:`); a re-entry cycle carries a verdict. | Stack overflow on input that is deep but not large. | <span class="proof-verdict">`check_stxc_smells.py`, recursion</span> | 1 |
| | An object of static storage duration in `src/` is never destroyed, or is trivially destructible. | Destructors at process exit while other threads run, or under the Windows loader lock. | <span class="proof-gate">`check_exit_statics.py`</span> | |
| | GUI.Forms' code makes a shared object with `make_library_shared`, never `std::make_shared`. | A GUI.Forms object and its control block taken from the program's `operator new` instead of GUI.Forms' allocator. | <span class="proof-gate">`check_std_rules.py`, `library-make-shared`</span> | |
| | Every variable is initialized at its declaration. | Reads of uninitialized memory. | <span class="proof-gate">STXC pass `initialised`</span> | 3 |
| F6 | Clang's path-sensitive analyzer reports nothing that is not a reviewed false positive. | Null dereference, use after free or move, and uninitialized reads on the paths it explores. | <span class="proof-verdict">`check_analyzer.py`</span> | |
| | A borrowed view is checked against its owner's generation in the sanitizer tree. | A view used after its owner changed shape, which AddressSanitizer misses while the old memory stays mapped. | <span class="proof-tested">`GUI_FORMS_CHECKED_BORROWS`</span> | 1 |
| | A memory error, undefined behavior or a leak fails the test that meets it. | Memory errors on the paths the suite runs. | <span class="proof-tested">AddressSanitizer, UndefinedBehaviorSanitizer, LeakSanitizer</span> | 1 |
| | STXlib's allocator page protocol keeps its invariant and never refuses the release of a held block, for any number of threads ([Memory and the allocator](reliability-memory)). | Lost releases, double frees and corrupted pages under concurrent release. | <span class="proof-proved">IC deduction, GenMC models (STXlib)</span> | |

## Results, conversions and declarations

| Label | Rule | What it prevents | Enforced by | HS |
|---|---|---|---|---|
| | First-party code compiles with no `-Wall -Wextra` warning. | What those warnings report: unused entities, sign comparisons, uses before initialization. | <span class="proof-compiler">`-Werror` (`GUI_FORMS_WARNINGS_AS_ERRORS`)</span> | |
| | No statement is unreachable; no value is assigned to itself; a `[[nodiscard]]` result is used. | Dead code that hides where a function ends; a setter whose parameter shadows its field and stores nothing; a skipped survival check. | <span class="proof-compiler">`-Werror=unreachable-code`, `-Werror=self-assign`, `-Werror=unused-result`</span> | 11 |
| | A macOS API newer than the deployment target is called only behind an availability check. | A crash on an older macOS. | <span class="proof-compiler">`-Werror=unguarded-availability-new`</span> | |
| | The C++ subset: no `auto`, `->`, lambdas, coroutines, ranges pipelines, defaulted comparisons or Objective-C blocks. | Hidden types, hidden execution and anonymous callbacks. | <span class="proof-gate">`check_house_style.py`</span> | 9, 11 |
| | A C library result whose failure matters is checked, or discarded as `static_cast<void>(...)` with the reason beside it. | Silent failures of output, formatting and file calls. | <span class="proof-gate">`check_cert_tidy.py`, `cert-err33-c`</span> | |
| | Static and thread-local tables are built at compile time. | An allocation or a throw before `main`, which nothing can catch. | <span class="proof-gate">`check_cert_tidy.py`, `cert-err58-cpp`</span> | |
| | A `for` loop counts with an integer. | A loop that never ends once a floating-point counter stops changing. | <span class="proof-gate">`check_std_rules.py`, `float-loop-counter`</span> | |
| | A standard facility whose result depends on the host, the locale or hidden state (`rand`, `strerror`, `setlocale`, `atoi`, `std::regex`, `clock`, `system`, floating `to_string` and the rest) is not used, or only under its stated condition; `src/` uses no iostreams. | Behavior that changes with the machine or its locale. | <span class="proof-gate">`check_std_rules.py`</span> | |
| | Conversions are explicit: no C-style cast, no implicit narrowing or sign change, no implicit conversion to or from `bool`; integers are fixed-width, container counters `std::size_t`. | Silent truncation and sign change; a pointer or a count read as a condition. | <span class="proof-gate">STXC passes `c-style-cast`, `narrowing`, `implicit-bool`, `integer-types`</span> | 9, 11 |
| | One declarator per declaration; public data only in a `struct`; a class that declares a copy, a move or a destructor declares all of them. | Declarations read wrongly; copy semantics broken by a forgotten member. | <span class="proof-gate">STXC passes `one-declarator`, `public-data-struct`, `special-members`</span> | |
| | No comma operator, no name that hides an outer one, no unused variable, parameter or function. | Expressions and names that read as something else. | <span class="proof-gate">STXC passes `comma`, `shadow`, `unused`</span> | 9 |
| | A virtual function or an override takes no default argument; no `<cctype>` (STXlib's `ascii.hpp` classifies characters). | One call taking different defaults through the base and the derived type; character classes that change with the locale. | <span class="proof-gate">STXC passes `virtual-default-argument`, `cctype`</span> | |
| | A constant or a function-like macro is `constexpr`, not `#define`, unless it carries a verdict. | Untyped text substitution. | <span class="proof-verdict">STXC pass `macro`</span> | |
| E5 | A constructor callable with one argument is `explicit`, unless it carries a verdict. | Conversions nobody wrote, picked by overload resolution. | <span class="proof-verdict">`check_stxc_smells.py`, implicit constructors</span> | 11 |
| E2 | `==` on computed floating-point values carries a verdict stating its tolerance. | Comparisons that flip with the last bit of rounding. | <span class="proof-verdict">`check_stxc_smells.py`, float equality</span> | 7 |
| H1 | A property value converts through `type()` and `as_type(...)`; a kind-level conversion outside the binding core carries a verdict. | Two conversion paths that disagree. | <span class="proof-verdict">`check_value_conversions.py`</span> | |
| H2 | Every numeric or index property declares its range, the property its range depends on, or that its type is its range. | A property value with no stated sane range. | <span class="proof-gate">`check_property_ranges.py`</span> | |

## Exceptions and stops

| Label | Rule | What it prevents | Enforced by | HS |
|---|---|---|---|---|
| G-EXC-1 | Every throw is caught or reaches a declared edge (a C ABI entry, an MCP handler, event dispatch, a host callback, a thread's entry function, `main`, a fail-fast gate); no exception type leaves a `noexcept` function, a destructor or an edge. | Unwinding through C frames, the operating system's event loop or STXlib; `std::terminate` from a `noexcept` function. | <span class="proof-gate">`check_exception_edges.py graph`</span> | 2, 11 |
| | Nothing escapes a `noexcept` function, a destructor, a move operation, `swap` or `main`. | The same, found unit by unit. | <span class="proof-gate">`check_cert_tidy.py`, `bugprone-exception-escape`</span> | 11 |
| E4 | `catch (...)` appears only in a declared edge. | A defect swallowed inside the library. | <span class="proof-gate">`check_exception_edges.py catch-all`</span> | 2 |
| G-EXC-2 | Every handler in a declared edge ends in a failure result, a refusal or `fail_fast`. | An edge that logs and reports success. | <span class="proof-gate">`check_exception_edges.py handlers`</span> | 2 |
| | Every entry from the operating system calls `call_failing_fast` or is `noexcept`. | An exception unwinding into a window procedure, a COM method, an AppKit selector or a GLib callback. | <span class="proof-gate">`check_native_boundaries.py`</span> | 2 |
| | Every thrown type derives from `std::exception`. | An exception that no boundary delivers to a typed channel. | <span class="proof-gate">STXC pass `thrown-type`</span> | |
| | No `std::abort`, `std::terminate`, `_Exit` or `quick_exit`; every stop goes through `fail_fast`. | A stop that reports neither what failed nor where. | <span class="proof-gate">`check_std_rules.py`, `bare-termination`</span> | |

## Casts

| Label | Rule | What it prevents | Enforced by | HS |
|---|---|---|---|---|
| G2 | A pointer cast is a byte view, an address value, storage, a first member or a typed function handle, through its STXlib helper. | A wrong use of a helper; it does not compile. | <span class="proof-compiler">static assertions in `stxlib/casts.hpp`</span> | 11 |
| G1 | No raw `reinterpret_cast`, C-style pointer cast or pointer-to-integer cast outside the helpers, the host surface and the allocator, in every platform's files. | Reinterpretation the helpers would refuse. | <span class="proof-gate">`check_casts.py`</span> | 11 |
| G3 | No object is read in place as a character type it is not, and nothing is written through a pointer whose `const` was removed. | Aliasing violations and writes to read-only objects. | <span class="proof-compiler">plugin cast pass (`GUI_FORMS_CAST_CHECK`)</span> | |
| S1–S5 | A cast that may break lifetime (S1), alignment (S2), representation (S3), provenance (S4) or a caller-supplied layout (S5) carries a verdict. | Undefined behavior from a dead, misaligned or wrongly typed object. | <span class="proof-verdict">`cast_smells.py`</span> | 11 |
| E6 | A `dynamic_cast` outside the generated C ABI catalog carries a verdict: a polymorphic downcast at a dispatch boundary. | Run-time type tests spread away from a boundary. | <span class="proof-verdict">`check_stxc_smells.py`, dynamic_cast</span> | 7 |

## Threads, waits and callbacks

| Label | Rule | What it prevents | Enforced by | HS |
|---|---|---|---|---|
| F4 | Every mutable global or static local is atomic, a lock, `thread_local` and trivially destructible, a `ProcessStatic`, guarded by an annotated lock, or written only before threads start. | Data races and destruction-order hazards on shared state. | <span class="proof-gate">`check_globals.py`</span> | 1, 5 |
| | Threads, locks, waits, stop tokens, atomic waits and files come from STXlib; `pthread` appears only in native code. | Host-chosen stack sizes, undefined lock misuse and missed wake-ups ([Threads](reliability-threads)). | <span class="proof-gate">`check_std_rules.py`</span> | 5 |
| STXC-CONC-W | Every blocking wait can be ended by the code that started it and is registered with its class and reason; no raw blocking I/O call sits outside STXlib's I/O layer. | Hangs: a wait no stop reaches, or a thread waiting on the thread that must wake it. | <span class="proof-verdict">`check_wait_rules.py`</span> | 5 |
| | Application code runs only through the call-out primitive, which holds the caller's lifetime token and returns whether the caller survived; an overridable handler is never called directly. | Code that goes on in a control or a window the application destroyed during the call. | <span class="proof-gate">`check_call_outs.py`</span> | 5 |
| | A component completes its state change before it notifies, and carries nothing taken from its state across the call. | A handler acting on half-changed state ([State and lifecycle](reliability-state)). | <span class="proof-tested">`hostile_handlers_tests`</span> | 5 |
| | No data race on the paths the C ABI's thread tests and the event stack run. | Races between threads. | <span class="proof-tested">ThreadSanitizer (`abi_tsan.py`)</span> | |
| F1 | In STXlib, guarded data is touched only with its lock held. | Unlocked access to shared data. | <span class="proof-compiler">Clang thread-safety analysis as errors (STXlib)</span> | |

## State and structure

| Label | Rule | What it prevents | Enforced by | HS |
|---|---|---|---|---|
| | A switch over a closed set has a default or names every enumerator, and a default never hides enumerators without a stated reason. | An unexpected value (a corrupted byte, an added enumerator, a newer peer's input) reaching no defined fallback. | <span class="proof-gate">`check_state_machines.py`, STXC pass `switch-default`</span> | 2 |
| | A stateful component's declaration and its generated contract lines, entry checks and fuzzer blocks agree. | Documentation, checks and tests drifting apart ([State and lifecycle](reliability-state)). | <span class="proof-gate">`ic_declarations.py check`</span> | 2 |
| | Every handle the C ABI hands out is a generation-checked integer identity; no issued token is a pointer or is cast to one. | A stale or forged handle reaching freed memory. | <span class="proof-gate">`check_abi_handles.py`</span> | 3, 4 |
| R5 | No reference points up the layer table ([Layer order](layer-order.md)). | Lower layers that depend on higher ones. | <span class="proof-gate">`check_layers.py`</span> | |
| | A control reads its look from the resolved product, never from the theme; control code that paints without the theme engine only decreases. | A theme that has to know controls. | <span class="proof-gate">`check_theme_asks.py`, `paint_census.py`</span> | |
| | Only files under `src/surface/<platform>/` include operating-system or platform headers; portable sources name no Win32 type; public headers name no renderer or platform type; the renderer-free core defines no Skia, Core Graphics or AppKit symbol. | Platform and renderer assumptions in the portable core. | <span class="proof-gate">`check_platform_headers.py`, boundary scripts in `cmake/`</span> | |
| | The core, controls and renderer call STXlib's mathematics, never the host's `sin`, `cos`, `tan`, `atan2` or `hypot`. | Different bits on different hosts ([Reproducible floating point](reliability-math)). | <span class="proof-gate">`host_trig_check.py`</span> | |
| | Shipped programs and the C ABI library import only the operating system's libraries; the C ABI library exports only its listed entry points; one compression and one PNG implementation are linked; the Windows build reads only its own runtime. | Behavior that depends on what the machine supplies. | <span class="proof-gate">`CheckSystemImports.cmake`, `CheckCAbiExports.cmake`, `audit_link_map.py`, `own_runtime.py evidence`</span> | |
| | STXlib's compiled objects call nothing outside a listed set of host functions. | Host calls nobody reviewed. | <span class="proof-gate">`check_object_surface.py` (STXlib)</span> | |
| | A call-free innermost loop keeps its values in registers, no constant is reloaded across an aliasing store, and a `noexcept` function carries no unwind code. | Spills, reloads and dead unwind paths in the library's hot code. | <span class="proof-verdict">`opt_lint.py`</span> | 8, 11 |
| | Each macOS binary lists each function once in its unwind table. | Exceptions aborting through duplicate unwind entries. | <span class="proof-gate">`check_unwind_unique.py`</span> | |

## Where the checks run

The source-text checks run in the `house-style` job on every change, with their fixture tests;
the native build jobs need it. clang-tidy, the analyzer and the STXC compiler passes run in
`source-gates (linux-x64)`: a pull request checks the units its change can reach, a push to
`main` every unit. The Linux exception graph and state-machine gate omit the native hosts
and the Skia renderer. The separate M4 check (`tools/host_audit/run.sh`) reads the macOS
build, including the Skia adapter and the C++ expressions in Objective-C++ methods.
It checks named AppKit callbacks with the surface exemption lifted for that report.
It follows statically resolved messages. Dynamic receiver selection, Objective-C
exceptions, external framework bodies and the separately built Skia archive remain
outside that analysis. The optimization lint and the
unwind-table check read the macOS arm64 objects; the boundary scripts, `check_native_boundaries.py`
and the ABI audit run in gui_forms_tests. The sanitizer and ThreadSanitizer trees are built on
request; Windows builds none. GUI.Forms checks UI-thread identity at run time and raises
`WrongThreadError` for wrong-thread use. Clang also checks direct access to the
frame poll's request snapshot and set of invalidated controls. A successful
`require_root_thread` authorizes the checked root only. The compiler trusts this
identity check and does not prove all UI access or the lifetime of aliases. `check_state_agreement.py` and `std_surface_census.py`
print reports and never fail; `check_exact_reserve.py` and `check_allocator_startup.py` run in no
CI job.

## Mandatory properties

Every module proves two properties. Memory: no read of uninitialized memory, no use of an object
after its lifetime ends, every index inside the storage it addresses. Concurrency: everything
that touches threading is proved safe, ownership across threads first. A proof is analyzer clean,
by construction (a generator that checks every access before it writes an FFT kernel),
exhaustive checked execution, or model checked within a stated bound. Sanitizer runs are
evidence, not proof.

## Auxiliary principles

These rules hold in review; no tool decides them. The detectors above ask the question behind
P7 to P13 once per site.

- **P1.** A `noexcept` function proves its promise: a precondition that rules out a throw is
  asserted through a non-throwing helper (`text_slice`, `push_within_capacity`). Prevents
  `std::terminate` with no report when the assumption fails.
- **P2.** An operation that may or may not take ownership says which in its result: taken, or
  refused and handed back. Prevents ownership inferred from a moved-from argument.
- **P3.** Storage becomes an object through placement new or `std::launder`, with its
  alignment asserted; a caller-supplied stride is checked against `alignof`. Prevents
  undefined behavior that tests rarely show.
- **P4.** Concurrency is correct by construction and proved when the program is built;
  run-time validation beyond the boundary check is a defect. Prevents checks that cost every
  call and still miss the failing interleaving.
- **P5.** Every wait can be ended by the code that started it: stop, then join; no thread
  waits on its own waker; a timeout is application policy, never the safety mechanism.
  Prevents hangs that a deadline only postpones.
- **P6.** A program is sane for any value a property is given, or stops at once through
  `fail_fast`. Prevents refusal paths nobody exercises.
- **P7.** Recursion over runtime-shaped data checks its depth limit before it starts; a deep
  owning structure is torn down iteratively. Prevents stack overflow on deep, small input.
- **P8.** An object that lives for the whole process is made so on purpose (`ProcessStatic`).
  Prevents leaks and double releases from an unowned pointer.
- **P9.** Computed floating-point values are compared with a stated tolerance; exact `==` is
  for change detection and exact zero or infinity. Prevents results that flip with rounding.
- **P10.** A constructor converts implicitly only where the conversion keeps the meaning, as
  the membrane string does from `const char*`. Prevents conversions nobody wrote.
- **P11.** Values downcast through `type()` and `as_type(...)`; a polymorphic `dynamic_cast`
  stays at a dispatch boundary. Prevents type tests spread through the code.
- **P12.** A loop that counts down or subtracts uses a type that holds the difference.
  Prevents an unsigned index that wraps.
- **P13.** A growing container grows geometrically (`reserve_one_more`); an exact `reserve` is
  for storage that stops growing. Prevents quadratic time in a run of appends.

## Where it lives

- Checkers: {src}`tools/` (`check_*.py`, `cast_smells.py`, `host_trig_check.py`),
  {src}`tools/stxc_passes/`, {src}`tools/opt_lint/`, {src}`code_integrity_checker/`.
- Verdicts and allowances: {src}`tools/stxc_smells/`, {src}`tools/stxc_passes/baselines/`,
  {src}`tools/cast_smells_baseline.txt`, {src}`tools/analyzer_baseline.txt`,
  {src}`manifests/wait_baseline.txt`, {src}`tools/opt_lint/baseline.txt`.
- Rule tables: {src}`tools/exception_edges.toml`, {src}`tools/cast_zones.toml`,
  {src}`tools/std_rules.toml`, {src}`tools/stxc_passes/passes.toml`, {src}`manifests/layers.toml`.
- Jobs: {src}`.github/workflows/` (`native.yml`, `state-machines.yml`, `exception-graph.yml`,
  `code-integrity.yml`, `native-platform.yml`).
- Compiler flags: {src}`CMakeLists.txt`, {src}`cmake/Hardening.cmake`.

## See also

- [STXC and published standards](reliability-stxc-standards): coverage and deviations.
- [GUI.Forms evidence](reliability-evidence): proved, tested and argued.
- [Repository tools](../dev/tools.md): how to run each checker.
