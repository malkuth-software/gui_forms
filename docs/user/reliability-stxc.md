# STXC: the rules the code is held to

STXC (Standard Technical eXtended C++) is the rule set GUI.Forms and STXlib
are written and checked against. This page says what is in it, why each
part is there, which industry rules it borrows, which ones it deliberately
does not follow and why, and which parts a machine checks on every change.

It is written for a reader who wants to know what the code promises and how
that promise is kept, not for a reader who already knows the standards.

The claim-by-claim proof is {src}`docs/integrity/STXC.md`: every claim
with the check that enforces it and where that check runs, every claim not
yet enforced listed as a gap, and the dependency bounds the design still
requires. Where this page and that one differ, that one governs.

## What STXC is made of

STXC starts from three things GUI.Forms already had, and changes none of
them:

- **The house style** (`HOUSE_STYLE.md` in the `notes` repository): how the
  code is written. Ownership, failure, types, procedures, and the C++ subset.
- **The state-machine procedure** (house style section 2, enforced by
  {src}`tools/check_state_machines.py`): every switch over a closed set has a
  defined answer for a value nobody expected, and every state machine says
  what an unexpected input does in each state.
- **The undefined-state procedure** (house style section 2, and the
  declarations described in [State and lifecycle](reliability-state)): a
  record holds only the fields of the state it is in, so contradictory
  states cannot be written down, and whatever the record's shape cannot
  exclude goes to the state machine's one fallback.

On top of those, STXC takes rules from five published standards, chosen one
by one rather than adopted whole:

| Standard | What it is |
|---|---|
| SEI CERT C++ | Rules against undefined behaviour and the common security mistakes of C++. |
| SEI CERT C | Its C sibling. Only where clang-tidy applies a C rule to C++ code (ERR33-C, FLP30-C); GUI.Forms has no C sources of its own. |
| JSF AV C++ | The rules written for the F-35's flight software. |
| AUTOSAR C++14 | The automotive industry's C++ rules. |
| MISRA C++:2023 | The current MISRA rules for C++. |

The goal is not to comply with any of them. The owner's instruction for the
audit that produced STXC was: "Our goal will not be to comply to their
standards but to superset a fusion of them and to document this ruleset as
part of our integrity documentation." Where a standard asks for something
the house style forbids, the house style wins: "Nothing that requires us to
change from house style can be allowed."

### Checks first, rules last

Most of STXC is not written rules at all. The owner's reasoning: "house
style is coding style and must be minimal. too many rules makes claude
grumpy. therefore what can be mechanically proven without the need to think
about it when it is done correctly, should be. not made a rule."

So STXC has three layers:

1. **Gates.** Checks that run in the build or in CI and fail on a
   violation. Someone who writes correct code never has to think about
   them. Most of STXC is here.
2. **Smells.** Detectors that find code a person should look at once ("this
   smells, we need a closer look at how this is used"). The person writes a
   verdict into a baseline file. After that the detector stays quiet about
   that site, and only new findings fail.
3. **Rules.** Only what a machine cannot check. There are five, and they
   are on this page, not in the house style.

None of it costs anything when the program runs, unless a section below
says otherwise. The owner: "costs nothing at runtime is what i like to
hear", and "too much validation and ceremonial code is a bad thing."

### A note on rule numbers

The JSF AV numbers were checked against the public document. The CERT
identifiers are those of the public CERT wiki. The AUTOSAR and MISRA
numbers come from the audit's rule table, which was written from memory of
those documents; they must be checked against a licensed copy before
anyone cites them outside this page.

## The properties every module must prove

Two properties are mandatory. They are not gates or rules: they are what
the gates and proofs exist to establish.

**Memory (STXC-CPP-8).** In all first-party code:

- nothing reads memory before it has been initialised (CERT EXP53-CPP);
- nothing uses an object after it has been freed or its lifetime has ended
  (CERT MEM50-CPP);
- every index and every range stays inside the storage it addresses (CERT
  CTR50-CPP and CTR52-CPP).

The owner: "lets treat no reading of uninitialized memory and use after
free and indice/range bounding as mandatory to prove by some way or
another."

**Concurrency (STXC-CONC).** "Everything that touches threading must be
proven concurrency-safe", with ownership across threads first (owner).

A proof can be any one of three kinds, and each module records which one it
uses:

| Kind | What it means |
|---|---|
| Analyser clean | A sound static analysis reports nothing: Clang's path-sensitive analyser for memory, Clang's thread-safety analysis for locks. |
| By construction | The code cannot express the error: a generator that checks every access before it writes the code, or a loop whose extent is fixed before it starts. |
| Exhaustive execution | Every input of a finite domain is run with every access checked. The FFT kernels are proved this way: what they touch depends only on the plan size and the processor tier, never on the data. |

Sanitizer runs over the test suite count as evidence, not proof, unless
they cover the whole domain.

## Gates

A gate is one check that fails the build or the CI job. The table says what
each one checks, which published rules it covers, and whether it runs
today. "1.0.7, item X" means it is being added in the 1.0.7 cleanup by the
named item of the STXC audit summary, together with the one-time fixes
that make it pass; until that item lands, the gate does not exist yet.

### Gates that run today

| Gate | What it checks | Rules it covers |
|---|---|---|
| Warnings are failures | The CI tree builds with `-Werror` (`GUI_FORMS_WARNINGS_AS_ERRORS`, {src}`tools/ci_build.py`). | Whatever the enabled warnings cover. |
| State machines | {src}`tools/check_state_machines.py`: every switch has a default or names every enumerator, and a default never hides enumerators without a stated reason. The `state-machine-gate` job fails on any such finding in the units a change reaches; the daily run checks the whole tree. It reported without blocking from 2026-11-17 until rollup 2. | JSF AV 194; MISRA 9.4.2; house style section 2 |
| Declared ranges | {src}`tools/check_property_ranges.py`: every numeric or index property states its range, the property its range depends on, or that its type is its range. | House style section 2 (STXC H2) |
| Exception escape graph | {src}`tools/check_exception_edges.py` `graph` over the facts {src}`tools/exception_graph/run.sh` writes from a configured Linux tree (the shared engine, controls and audio; the native host adapters and the Skia renderer are not in that tree), on every pull request and push: every throw is caught or reaches a declared edge, and no exception type leaves a `noexcept` function, a destructor or an edge (G-EXC-1). | STXC-EXC; CERT ERR55-CPP |
| House style | {src}`tools/check_house_style.py`: the house style's C++ subset (no `auto`, no lambdas, `(*p).member`, and the rest of section 11). | House style section 11 |
| Lifetime rules | {src}`tools/check_lifetime_rules.py`: borrows that could outlive what they borrow. | House style section 1; CERT EXP54-CPP in part |
| Standard-library rules | `tools/check_std_rules.py`: which `std::` facilities may appear where. | House style section 11 |
| Object surface | STXlib's `tools/check_object_surface.py`: the compiled objects call nothing outside a listed set of host functions, each with its reason. | JSF AV 24 (as a measured list) |
| System imports | {src}`cmake/CheckSystemImports.cmake`: a shipped program imports only the operating system's libraries. | |
| Native boundaries | {src}`tools/check_native_boundaries.py`: every entry from the operating system goes through a fail-fast gate. | CERT ERR50-CPP's exception, at the host boundary |

`tools/check_state_agreement.py` (a component's declared states agree with
what its code does) runs in the house-style job as a report: it lists
candidates and never fails, so it is not a gate.

### Gates added in 1.0.7

**Compiler and clang-tidy checks** (audit summary, item D1):

| Gate | What it checks | Rules it covers |
|---|---|---|
| `-Werror=unreachable-code` | No statement that can never run. | JSF AV 186; MISRA 0.0.1 |
| No float loop counters | A `for` loop counts with an integer. Past 2^53, `y += 1.0` stops changing `y` and the loop never ends. | CERT FLP30-C; JSF AV 197 |
| No bare `abort`, `terminate`, `_Exit` | Every stop goes through `fail_fast`, which reports what failed and where. The automation runner's exit status is the one exception. | CERT ERR50-CPP; MISRA 18.5.2 |
| One declarator per declaration | `int a, b;` becomes two declarations. The generated FFT kernels get this from their generator (item C1). | JSF AV 152; AUTOSAR A7-1-7; MISRA 10.0.1 |
| No comma operator | | JSF AV 168; MISRA 8.19.1 |
| No C-style casts | | JSF AV 185; AUTOSAR A5-2-2; MISRA 8.2.2 |
| Switches are complete | A default, or every enumerator named (the house-style form). | JSF AV 194; MISRA 9.4.2 |
| `constexpr` instead of macros | No `#define` for constants or for function-like macros. STXlib's `early_exit.hpp` is reviewed as a smell, not rewritten blindly. | JSF AV 29, 30, 31; AUTOSAR A16-0-1; MISRA 19.0.2 |
| Public data means a struct | A class with public data members is declared `struct`. | JSF AV 67; AUTOSAR M11-0-1 |
| `-Wshadow` | No name hides another in an outer scope. | AUTOSAR A2-10-1; MISRA 6.4.1 |
| No implicit narrowing or sign change | | AUTOSAR A4-7-1; MISRA 7.0.5, 7.0.6 |
| Overriders keep default arguments | An override does not give a parameter a different default. Seven sites in `painter.hpp` were real bugs. | MISRA 13.3.2 |
| Special members all or none | A class that declares one of copy, move or destructor declares them all. | AUTOSAR A12-0-1; MISRA 15.0.1 |
| Every variable initialised | At its declaration. The FFT kernels, proved by items C1 and C2, are exempt. | AUTOSAR A8-5-0; MISRA 11.6.1, 11.6.2; CERT EXP53-CPP |
| No `<cctype>` | STXlib's `ascii.hpp` instead, whose answers do not depend on the locale. | MISRA 24.5.1 |
| No unused variables, parameters or functions | | AUTOSAR A0-1-x; MISRA 0.2.x |
| Thrown types derive from `std::exception` | | AUTOSAR A15-1-1 |
| No implicit conversion to or from `bool` | Applied by automatic fixes, then held. | MISRA 7.0.1, 7.0.2 |
| `noexcept` means nothing escapes | clang-tidy `bugprone-exception-escape` reports nothing (item A5). | CERT DCL57-CPP, ERR55-CPP; AUTOSAR A15-5-1 |
| Static tables are built at compile time | clang-tidy `cert-err58-cpp` reports nothing: no allocation before `main` (item A6). | CERT ERR58-CPP; AUTOSAR A3-3-2 |
| Results are checked | clang-tidy `cert-err33-c` reports nothing. A result ignored on purpose is written `static_cast<void>(...)` with a comment saying why its failure does not matter (item A7). | CERT ERR33-C |
| Path-sensitive analyser | {src}`tools/check_analyzer.py`: Clang's `clang-analyzer-*` checks report nothing that {src}`tools/analyzer_baseline.txt` does not list as proved false, with the reason. Pull requests and pushes analyse the units their change reaches; the daily run analyses every unit (item F6). | CERT EXP34-C, ARR30-C, MEM31-C in part |

**Integer types** (item D2). A one-time rewrite by a Clang tool: a counter
over a container becomes `std::size_t`, and other `int` and `unsigned`
become fixed-width types. Loops that count down or subtract (`i >= 0`,
`a - b`) are flagged as smells instead, because rewriting them blindly can
turn a working loop into an endless one. The gate then holds the result.
Covers JSF AV 209, AUTOSAR A3-9-1, MISRA 6.9.2.

**Pointer casts** (items B1 to B3):

| Gate | What it checks | Rules it covers |
|---|---|---|
| Cast helpers | One `constexpr` helper per allowed kind of cast (listed under "The cast kinds" below), each with static assertions, so a wrong use does not compile. | JSF AV 182 (as a closed list) |
| Zone gate (G1) | No raw `reinterpret_cast`, C-style pointer cast or pointer-to-integer cast outside three places: the helpers, the host-surface directories, and the allocator (`stx_minmallocpp`, `src/core/allocation/`). It reads every platform's files, not only those the macOS build compiles. | JSF AV 182; AUTOSAR A5-2-4; MISRA 8.2.5 |
| Type check (G3) | The audit's clang tool (`tools/gfsym`) fails on a cast that is provably wrong: a non-character type read through a different character type, or `const` removed and then written through. | CERT EXP55-CPP; AUTOSAR A5-2-3; MISRA 8.2.3 |

**The FFT kernels** (items C1 and C2). The generator of the small kernels
checks every memory access against its extent before it writes any code,
and refuses to write a kernel that would read or write outside; it also
emits static assertions tying the lane width it assumed to the processor
tier's. The hand-ported kernels are proved by exhaustive execution: a build
switch makes every lane load and store check its extent, and every plan
size up to a stated limit runs on every SIMD tier. The argument for sizes
above the limit is written in STXlib's `proofs/REPORT.md`. Release builds
are unchanged.

**Concurrency** (items F1, F2, F4, F5):

| Gate | What it checks |
|---|---|
| Clang thread-safety analysis | `-Werror=thread-safety`. Fields guarded by a mutex say so, functions that need a lock say so, and the window thread is modelled as a capability, so touching a control from another thread does not compile. The runtime `WrongThreadError` stays as the boundary check. |
| Lock-free protocols | The allocator's cross-thread ownership, channels, `AtomicPool` and atomic waits are model-checked: the existing interleaving checker, plus a checker for weak memory orderings. Each obligation is discharged in STXlib's `proofs/ic/GATE.md`. |
| Globals | Every mutable global or static local is one of: atomic; `thread_local` and trivially destructible; guarded by an annotated lock; or written only before threads start, behind a constant-initialised flag. Covers JSF AV 207 and MISRA 6.7.1, 6.7.2. |
| ThreadSanitizer | The whole test suite under TSan on every integration build. Evidence, not proof. |

**Layering** (item R5, with the restructure). A table of which code areas
may refer to which, and a check that fails on any new reference that goes
the wrong way.

## Smells

A smell is a finding that needs one human look. Each detector writes its
findings; a person reviews each one once and records a verdict (fixed, or
fine and why) in the smell's baseline file. The build fails only on a
finding the baseline does not hold. Baselines live beside their detector,
one file per smell: in GUI.Forms the group E smells under
`tools/stxc_smells/`, the cast smells in `tools/cast_smells_baseline.txt`,
the catch-all sites in `tools/catch_all_baseline.txt` and the value
conversions in `tools/value_conversion_verdicts.txt`; STXlib keeps the same
names under its own `tools/`.

| Smell | What it flags | Item |
|---|---|---|
| S1 lifetime | A pointer cast to an object type whose result is used without a placement-new or `std::launder` of that type reaching it. | B4 |
| S2 alignment | A cast whose target needs more alignment than its source has, with no assertion covering it. | B4 |
| S3 representation | A cast between two different non-character object types (for example `Complex64*` to `double*`). | B4 |
| S4 provenance | An integer turned into a pointer, outside the allocator. | B4 |
| S5 caller-supplied layout | A pointer formed from a stride or offset the caller supplied, with no `% alignof` check. Runs on the C ABI record walks too, although they are host surface. | B4 |
| Recursion bounds | Every function in a call-graph cycle carries a machine-readable bound naming the limit constant it relies on (for example `maximum_control_tree_depth`) and its stack cost per level. An unannotated cycle fails. The re-entry cycles (invalidation, pointer capture, the composite evaluator, docking focus, overlay closing) each get one look. Covers JSF AV 119, AUTOSAR A7-5-2, MISRA 8.2.10 as bounded rather than forbidden. | E1 |
| Float equality | `==` on computed floating-point results with no stated tolerance. Change detection, exact zero or infinity tests, and value types' own `operator==` are cleared automatically. Covers JSF AV 202. | E2 |
| Raw `new` not immediately owned | A `new` whose result is not handed straight to an owner. A deliberate immortal singleton gets a verdict. Covers AUTOSAR A18-5-2, MISRA 21.6.2, CERT MEM51-CPP. | E3 |
| Catch-all outside a boundary | `catch (...)` anywhere but a named boundary function. Covers AUTOSAR A15-3-4. | E4 |
| Implicit single-argument constructors | A constructor with one argument that is not `explicit`. The membrane string's conversion from `const char*` is a recorded verdict. Covers AUTOSAR A12-1-4, MISRA 15.1.3. | E5 |
| Raw `dynamic_cast` | A `dynamic_cast` outside the generated C ABI catalogue. Downcasts are meant to go through GUI.Forms' own downcast mechanism (see the deviation for JSF AV 178). | E6 |
| Count-down and subtracting loops | Left by the integer-type rewrite for a person to check. | D2 |
| Hand-written value conversions | A call to the kind-level conversions (`convert_binding_value`, `binding_value_to_bool` and the rest) outside the binding core, where `type()` and `as_type(...)` are the one conversion path ({src}`tools/check_value_conversions.py`, run in the house-style job). | H1 |

## Rules

These are the only parts of STXC that a person has to keep in mind, because
no tool can decide them.

**1. A `noexcept` function proves its own promise (STXC-CPP-1).**
`noexcept` promises that nothing beneath it throws, including library calls
that would throw only if their precondition failed. When the code knows the
precondition holds, it says so with an assertion, through a non-throwing
helper. For example, slicing a `std::string_view` at an offset already known
to be in range goes through a `noexcept` slice that asserts the range,
instead of calling `substr` and hoping. If the assumption is ever wrong, the
program stops with a report instead of terminating silently. (The gate
above finds every unproved call; this rule says how to prove one.)

**2. Ownership is stated in the result (STXC-CPP-5).** An operation that
may or may not take ownership of what it is given says which in its result:
"taken", or "refused, here it is back". The caller never works it out from
whether its argument looks moved-from. `WorkspaceTransaction::open_window`
is the case that prompted this (item A8).

**3. The cast kinds.** A pointer cast is allowed only as one of these kinds,
each with a helper that checks what can be checked at compile time:

| Kind | Helper | What it guarantees |
|---|---|---|
| Byte view | `byte_view` | The target is `std::byte`, `unsigned char` or `char`, and `const` is kept. Reading any object's bytes this way is defined behaviour. |
| Address value | `address_value` | A pointer becomes a `std::uintptr_t`, for ordering, overlap tests and hashing. Nothing turns it back into a pointer. |
| Storage | `storage_as<T>` | The storage is aligned for `T` (asserted) and the result is laundered, so the object placed there is the one read. |
| First member | `first_member_of<Capability>` | The type has standard layout and the member is at offset zero (both asserted), the one case where the language lets a pointer to an object and to its first member stand for each other. |
| Function handle | a typed handle | A function pointer stored as a handle is cast back only to its exact stored type. |

The allocator and the host surface may cast directly, because carving
storage and talking to the operating system is their job. The allocator's
casts are covered by its own proofs (STXlib's IC engine and its ESBMC
harnesses), and the smells still run there.

**4. Concurrency is correct by design (the principle behind STXC-CONC).**
Shared state, freedom from races and deterministic outcomes are designed
in and proved when the program is built. They are not defended by checks at
run time. A proof that costs nothing at run time is preferred, and
validation or ceremony beyond that is itself a defect. The owner:
"high-integrity code design principles (especially around shared state,
race conditions, and deterministic outcomes) manages concurrency for faster
execution without compromising correctness."

**5. The mandatory properties.** Memory and concurrency, as stated above,
proved for every module by one of the three accepted kinds, with the kind
recorded.

## Deviations

These are the places where STXC knowingly does not follow a rule of one of
the standards. Each has its reason. Most follow from the house style, which
STXC never overrides.

### From CERT C++

| Rule | What STXC does instead | Why |
|---|---|---|
| MEM52-CPP: handle every allocation failure | The interface's own structures are not built to recover from running out of memory; content (a file, an image, a document) is bounded and its allocation failure is a named failure. | House style section 2. A toolkit that tried to survive exhaustion in every internal structure would be larger and less predictable, not safer. |
| ERR50-CPP: do not terminate abruptly | `fail_fast` stops the program after reporting what failed and where. | CERT's own exception ERR50-CPP-EX1 allows a stop after reporting. A defect that continues running is worse than one that stops. |
| DCL50-CPP: no C-style variadic functions | Allowed for a declared-only overload used inside an unevaluated `sizeof` in a type trait (STXlib `detail/construct.hpp`). | CERT's own exception DCL50-CPP-EX1. Nothing is ever called. |
| OOP50-CPP: no virtual calls in destructors | Allowed in a destructor of a `final` class. | A `final` class has no derived class, so the call can only reach the class's own function. It is well defined. |
| DCL51-CPP: no reserved identifiers | Allowed where the host's own interface uses them (`__ulock_wait`). | Host surface (below). |

### From JSF AV C++

| Rule | What STXC does instead | Why |
|---|---|---|
| AV 8: ISO C++ 2002 | C++20. | The house style fixes the language mode; the 2002 standard predates most of the safety tools STXC relies on. |
| AV 113: one exit per function | Early returns are allowed. | House style section 9 asks for early exits: they keep the main path straight and the failure cases visible. |
| AV 190 and 191: no `continue`, `break` only in switches | Both allowed. | The same reason: they keep loop bodies flat and their exits visible. |
| AV 208: no exceptions | Exceptions at failure, adapter and dispatch boundaries that need them; STXlib's own code builds without them. | House style section 11. Native unwinding never crosses a boundary in either direction. |
| AV 151: no magic numbers | Not adopted. | A named constant for every literal hides the formula it belongs to. The house style keeps formulas intact (section 9). |
| AV 153: no unions | Allowed inside STXlib's vocabulary types. | They implement the result and optional types that make contradictory states unrepresentable (house style section 2). |
| AV 178: downcasting only through virtual functions | Through GUI.Forms' own downcast mechanism, written like `dynamic_cast` but resolved like a static cast; a raw `dynamic_cast` is a smell (E6). | The owner: "we had/have our own manual casting that's supposed to be efficient and our own source-dependent dynamic cast". Where that mechanism lives today is still being located (audit summary, open item 1). |
| AV 215: no pointer arithmetic | Allowed in kernels whose accesses are proved (the FFT generator and exhaustive checks) and in the allocator. | The proofs cover what the rule protects against, at no cost when the program runs. |
| AV 17, 21, 22, 24, 25: no `errno`, signals, stdio, `getenv` or `time.h` | Allowed in the host surface and in the automation tools. | That code exists to talk to the operating system. |
| AV 26 and 31: only include guards in the preprocessor | `#pragma once` and platform `#if` are allowed. | Every compiler GUI.Forms supports honours `#pragma once`, and platform selection has to happen somewhere. |
| AV 206: no allocation after initialisation | Not in 1.0.7. A hardened build gets a fixed memory block sized at build time and refuses when it is full (item G1), and allocation after start-up is measured (G2). The literal rule needs "strict forms" and is designed now, built later (G3). | A retained-mode toolkit allocates while it runs; meeting the rule literally needs forms laid out in advance. |
| AV 1 and 3: function size and complexity | Reported, not gated. Reviewed again after the restructure. | The owner: "probably a safe bet to ignore for now and see if it still hits us after the restructure." |

### From AUTOSAR and MISRA

| Rule | What STXC does instead | Why |
|---|---|---|
| A switch's default must be present | A switch that names every enumerator, leaves from each case and reaches its fallback right after the switch may omit `default`. | House style section 2: omitting it keeps the compiler's warning when someone adds an enumerator. |
| No placement new (MISRA 21.6.3) | Allowed in the allocator and in storage helpers (`storage_as`). | It is how storage becomes an object with a lifetime; the lifetime smell (S1) checks each use. |
| No `memcpy`, `memmove`, `memcmp` (MISRA 24.5.2) | Allowed on trivially copyable data. | A byte copy is the defined way to reinterpret bytes (it replaces unsafe casts, item B5). |
| No bitwise operations on signed types | Allowed where the value is known non-negative. | Fixed-width types from the integer rewrite make the cases visible. |
| No C arrays (AUTOSAR A18-1-1, MISRA 11.3.1) | Allowed for fixed bounds. | House style section 11: fixed arrays for real bounds; STXlib's public headers may not use `std::` types at all. |
| No `#pragma` (MISRA 19.6.1), no stdio (MISRA 30.0.1) | `#pragma once` everywhere; stdio in tools and host code. | As AV 26 and AV 22 above. |

### The host surface

Code whose job is to talk to the operating system or the windowing system
(the platform hosts, STXlib's `src/hosted/`, the C ABI's foreign side) does
not count against the rules a portable program would break by calling the
system. The owner: "Anything part of our surface to the host technically
does not count." Such code is still checked where a check makes sense: it
enters through fail-fast gates, its imports are listed, and the
caller-supplied-layout smell (S5) runs on it.

## What comes later

- **Braces on every body.** The owner prefers it ("it is explicit. there is
  no way to misunderstand the code, then"). It lands as an automatic format
  step after the restructure, not by hand. Covers MISRA 9.3.1.
- **Function size and complexity**, looked at again after the restructure.
- **Literal JSF AV 206**, strict forms, in the Raspberry Pi phase.

## Where this came from

STXC was decided in the STXC audit of 2026-11-28 (the coordination
repository's `desks/coordinator/roadmap/STXC_AUDIT_LEDGER.md` holds every
decision with the owner's words; `STXC_AUDIT_SUMMARY.md` is the work list
whose item numbers this page cites). The audit tool's rule table, with the
detectors behind each count, is `tools/compliance/rules.py` in the audit
workspace.

### Inputs

The owner set the direction and made each decision quoted on this page:
the fusion of standards instead of compliance, house style always winning,
the host-surface exemption, checks rather than rules, the mandatory memory
properties, the concurrency principle, fail-fast stops for throwing
listeners in `noexcept` teardown, compile-time static tables, CRC-32C and
the moves of the 1.0.7 cleanup, the treatment of downcasting, and braces as
a later format step. The audit (the Mythos audit tool, then the review
recorded in the ledger) supplied the counts and the reading of the code
that each decision was put on.
