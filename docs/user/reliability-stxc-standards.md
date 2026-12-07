# STXC and published standards

STXC takes rules from SEI CERT C++, SEI CERT C (only where clang-tidy applies a C rule to C++
code: ERR33-C, FLP30-C), JSF AV C++, AUTOSAR C++14 and MISRA C++:2023, one by one. It complies
with none of them as a whole: where a standard asks for something the house style forbids, the
house style holds. CERT identifiers are those of the public CERT wiki; JSF AV numbers are those
of the public JSF AV document. The rules themselves, and what enforces each, are on
[STXC rules](reliability-stxc).

## What the checked rules cover

| STXC rule | CERT | JSF AV |
|---|---|---|
| No uninitialized read, no use after free, indices in range (mandatory properties) | EXP53-CPP, MEM50-CPP, CTR50-CPP, CTR52-CPP | |
| Path-sensitive analyzer clean (F6) | EXP34-C, ARR30-C, MEM31-C, in part | |
| No unreachable statement | MSC12-C | 186 |
| Integer loop counters | FLP30-C | 197 |
| Every stop through `fail_fast` | ERR50-CPP | |
| One declarator; no comma operator; no C-style cast | | 152; 168; 185 |
| Complete switches | | 194 |
| `constexpr` instead of macros | | 29, 30, 31 |
| Public data means a `struct` | | 67 |
| Nothing escapes `noexcept`; the exception graph (G-EXC-1) | DCL57-CPP, ERR55-CPP | |
| Static tables at compile time; checked C library results | ERR58-CPP; ERR33-C | |
| Pointer casts through helpers and zones (G1, G2, G3) | EXP55-CPP | 182 |
| Fixed-width integer types | | 209 |
| Recursion bounded, not forbidden (E1) | | 119 |
| Floating-point equality with a tolerance (E2) | | 202 |
| `new` handed to an owner (E3) | MEM51-CPP | |
| Mutable globals (F4) | | 207 |
| Borrows refuse temporaries | EXP54-CPP, in part | |
| STXlib's listed host functions | | 24, as a measured list |

## Deviations

| Standard rule | What STXC does instead | Why |
|---|---|---|
| CERT MEM52-CPP: handle every allocation failure | The interface's own structures are not built to recover from exhaustion; content (a file, an image, a document) is bounded, and its allocation failure is a named failure. | A toolkit that tried to survive exhaustion in every internal structure would be larger and less predictable (house style section 2). |
| CERT ERR50-CPP: do not terminate abruptly | `fail_fast` stops the program after reporting what failed and where. | CERT's own exception ERR50-CPP-EX1. |
| CERT DCL50-CPP: no C-style variadic functions | A declared-only variadic overload inside an unevaluated `sizeof` in a type trait (STXlib `detail/construct.hpp`). | DCL50-CPP-EX1: nothing is called. |
| CERT OOP50-CPP: no virtual call in a destructor | Allowed in a `final` class's destructor. | The call can reach only the class's own function. |
| CERT DCL51-CPP: no reserved identifiers | Where the host's interface uses them (`__ulock_wait`). | Host surface (below). |
| JSF AV 8: ISO C++ 2002 | C++20. | The house style fixes the language mode. |
| JSF AV 113: one exit; AV 190, 191: no `continue`, `break` only in switches | Early returns, `continue`, and `break` outside switches. | They keep the main path straight and the exits visible (house style section 9). |
| JSF AV 208: no exceptions | Exceptions at failure, adapter and dispatch boundaries; STXlib builds without them. | House style section 11; an unwind never crosses a boundary. |
| JSF AV 151: no literal constants in code | Not adopted. | A named constant for every literal hides the formula (house style section 9). |
| JSF AV 153: no unions | Unions inside STXlib's vocabulary types. | They implement the result and optional types (house style section 2). |
| JSF AV 178: downcast only through virtual functions | Values downcast through `type()` and `as_type(...)`; a polymorphic `dynamic_cast` at a dispatch boundary carries a verdict (E6). | One conversion path; run-time type tests only at boundaries. |
| JSF AV 215: no pointer arithmetic | In the FFT kernels, whose accesses are proved, and in the allocator. | The proofs cover what the rule protects against. |
| JSF AV 17, 21, 22, 24, 25: no `errno`, signals, stdio, `getenv`, `time.h` | In the host surface and the automation tools. | That code exists to talk to the operating system. |
| JSF AV 26, 31: include guards only | `#pragma once` and platform `#if`. | Every supported compiler honors `#pragma once`. |
| JSF AV 206: no allocation after initialization | Allocation after start-up is allowed. A high-integrity build can serve every allocation from one block of fixed size (`GUI_FORMS_HIGH_INTEGRITY_MEMORY`), which refuses once full. | A retained-mode toolkit allocates while it runs. |
| JSF AV 1, 3: function size and complexity | Not gated; judged in review. | House style asks a procedure for visible stages and intact formulas (sections 6 and 9), which no size limit measures. |
| AUTOSAR and MISRA: every switch has a `default` | A switch that names every enumerator and reaches its fallback right after may omit `default`. | It keeps the compiler's warning for an added enumerator (house style section 2). |
| MISRA: no placement new | In the allocator and in `storage_as`. | How storage becomes an object; the lifetime smell (S1) checks each use. |
| MISRA: no `memcpy`, `memmove`, `memcmp` | On trivially copyable data. | The defined way to reinterpret bytes. |
| AUTOSAR and MISRA: no bitwise operation on a signed type | Where the value is known non-negative. | Fixed-width types make the cases visible. |
| AUTOSAR and MISRA: no C arrays | For fixed bounds. | House style section 11; STXlib's public headers use no `std::` types. |
| MISRA: no `#pragma`, no stdio | `#pragma once` everywhere; stdio in tools and host code. | As JSF AV 26 and 22. |

## The host surface

Code whose job is to call the operating system or the window system (the platform hosts,
STXlib's `src/hosted/`, the C ABI's foreign side) is exempt from the rules a portable program
breaks by calling the system. It is not exempt from the checks that apply there: it enters
through fail-fast gates, its imports are listed, and the caller-supplied-layout smell (S5) runs
on it.

## See also

- [STXC rules](reliability-stxc): each rule, what it prevents and what enforces it.
- [Style guide](../dev/style.md): the house style STXC contains.
