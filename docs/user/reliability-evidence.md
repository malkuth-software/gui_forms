# Checking a build

A framework-dependent Windows Forms application inherits its services
from the installed .NET runtime: what a deployed program can do depends
on a machine its author never sees. A C++ program links GUI.Forms from
static archives, so the delivered executable is the evidence. Two applications built on the same GUI.Forms
release can expose different services, and the difference is decided
in three places, in this order: the configuration, what the linker kept,
and what the running program does.

Check them in that order, because each step narrows the next. A service
the configuration compiled out needs no symbol inspection, and a symbol
the linker removed cannot appear at run time. Keep the application, the
libraries and the configuration together when reproducing a result.

## Choose the services the application needs

A normal desktop application can take its appearance from its launch
environment, accept a file dropped from another program or offer
automation to a client. A dedicated display often has a smaller set of
inputs, and every input it lacks is one it never has to defend.

Configure with `GUI_FORMS_HIGH_INTEGRITY=ON` to remove selected automatic
inputs and services. The option applies to the libraries, the public
declarations seen by consumers and the C interface, so a client cannot
compile against a service the library lacks. CMake reports a conflicting
switch even when it comes from an earlier configuration. A separate
build directory makes the differences easier to inspect.

| Service | Restricted build |
|---|---|
| Startup | Omits automatic environment and user-locale reads and the theme request from arguments and the environment. |
| Native services | Removes external drops, frame capture and selected host services. Clipboard text has a separate explicit allowance. |
| Automation and audio | Requires MCP and the audio service to be off. |
| C interface | Retains the table layout. Entries for unavailable services are null. |
| Application fonts, hosted content, user themes and inline styles | Explicit calls can retain these facilities. Unused code is eligible for link-time removal. |

The last row gives a weaker assurance than the others, and the
difference matters for a review. Compiling out an automatic request
removes it whatever the application does: a program cannot restore the
omitted startup code by calling it. Removing an unused function at link
time depends on the program: one that adds a call to load a theme
changes the result.

{src}`cmake/HighIntegrity.cmake` sets the runtime and link options,
selects the native STXlib allocator, fixes a single mathematical and
CRC-32C implementation and configures storage for XML. A [fixed
allocation region](../dev/strict_forms.md) is a separate choice. Include
peak storage for replacements as well as the steady-state working set in
a memory budget.

## Inspect the executable

A configuration states intent; the linked program is what ships. Build
the `gui_forms_high_integrity_surface` target to examine the linked
example. Its result describes that example only, so apply the same
symbol policy to the application you intend to deliver.

* {src}`cmake/CheckSystemImports.cmake` examines the libraries imported
  by a program or the C ABI module. The usual packaged build links the
  C++ runtime into the module. A macOS build using a shared runtime has
  an explicit allowance.
* {src}`cmake/CheckObjectSurface.cmake` compares defined and undefined
  symbols against forbidden patterns. An object file can reveal a
  dependency introduced by the compiler as well as one written in C++.
* STXlib's [component inspection][surface] matches references against
  definitions within the component and examines what remains. For
  example, an allocator may need virtual memory from the host while its
  list of permitted imports still excludes the host allocator. A
  required reference acts as a positive control: an inspection that
  cannot find it is not looking.

Symbol inspection cannot identify every destination of an indirect call
supplied by the application, or determine what data a program passes to
a permitted service. Review the host interfaces and the application that
supplies them together.

### Compiler and linker protection

The default hardening configuration in {src}`cmake/Hardening.cmake` uses
stack protection and fortified library operations where the compiler
knows the object size. The configuration varies with the target: for
example control-flow protection on x86-64, branch protection on Linux
arm64, Control Flow Guard on supported Windows builds and read-only
relocations on Linux. The toolchain, loader and processor determine
which protections are active, so check them on the target, not the
build machine.

## Inspect the C interface

A binding written against one release must keep working against the
next. A client obtains a versioned table through `gf_abi_get_table`.
Within a major version an extension goes at the tail of a table, so
check the negotiated size before reading a later slot, then check the
slot before using an optional service.

{src}`tools/abi_audit.py` reads {src}`include/gui_forms/c/gf_abi.h` and
compares its declarations with {src}`manifests/abi/gf_abi.json`. The
restricted vocabulary of fixed-width scalars, explicitly laid out records
and typed function pointers gives bindings a common description of size,
alignment and calling conventions. The
[C ABI conformance kit](c-abi-conformance-kit.md) exercises a client
against an actual library.

A layout comparison cannot determine what an operation does on failure.
For that question use the [behavioral declarations](reliability-state.md)
and the tests they describe.

## Inspect a running application

Choose a build that exposes the behavior you need to observe. Checked
borrows and the address sanitizers share one configuration;
ThreadSanitizer needs another, and neither is the binary you ship.

| Question | Method |
|---|---|
| Does a view still refer to its original collection? | Enable `GUI_FORMS_CHECKED_BORROWS`. A structural edit may leave an address mapped while changing the identity of its contents. |
| Does a particular execution access released storage or perform undefined arithmetic? | Use the AddressSanitizer and UndefinedBehaviorSanitizer configuration. The default sanitizer route allows allocation interception. |
| Do two threads access a shared object without the required synchronization? | Run the relevant workload under ThreadSanitizer in a separate build. |
| Does the delivered module use its intended allocation route? | Examine the [allocation routes](reliability-memory.md#allocation-routes) and inspect the release binary separately. |

Sanitizer jobs can be requested in {src}`.github/workflows/native.yml`.
Record which tests ran, including the host and window tests: a
successful build alone says nothing about the paths exercised.

For an unexpected visual difference, start with the same fonts, scale,
theme and drawing inputs. The bundled font digests in
{src}`assets/fonts/bundled-fonts.sha256` identify the faces used by the
build. Comparing the text raster, geometry and
[arithmetic](reliability-math.md) separately can isolate the first
difference.

## Runtime diagnostics

A fault that repeats every frame would bury a log at 60 entries a
second. GUI.Forms counts refusals through
{src}`include/gui_forms/metrics/metrics/metrics.hpp`. An arrangement
outside its slot or a stale image identity produces a diagnostic on the
first, second, fourth and eighth occurrence and each subsequent power of
two, so a persistent fault stays visible without an entry for every
frame.

[surface]: https://github.com/malkuth-software/stxlib/blob/6790bc266c0908b6e8cf8905b5a17984e0b81cc6/tools/check_object_surface.py
