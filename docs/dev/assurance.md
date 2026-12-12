# High-integrity software engineering

GUI.Forms is developed in STXC, a dialect of C++20 designed for high-integrity software. STXC incorporates selected provisions of the Joint Strike Fighter Air Vehicle C++ coding standards, MISRA C++:2023, AUTOSAR C++14 and the SEI CERT C and C++ coding standards, together with additional requirements developed for GUI.Forms and its companion library, STXlib.

The principal objective of the language is to eliminate undefined behavior by construction wherever practical, and to make the conditions under which the remaining operations are valid explicit and independently verifiable.

This objective extends to the design of the libraries themselves. GUI.Forms implements its own facilities for memory allocation, object lifetime, type conversion, concurrency, numerical computation and I/O. Each facility defines the conditions under which it operates, the resources it consumes and the behavior of its interfaces when those conditions cannot be met.

Much of this work concerns properties that are difficult to establish in conventional C++ programs, particularly those employing dynamic allocation, polymorphism, asynchronous execution and extensive interaction with foreign code. These facilities are fundamental to a general-purpose graphical environment. GUI.Forms retains them, subject to a set of restrictions on their implementation and use.

The resulting programming model supports dynamically constructed interfaces, runtime composition, data binding, multithreaded computation and programmatic inspection within a common framework of ownership, execution and failure semantics.

The same engineering requirements apply to the ordinary desktop distribution. For applications requiring a more restricted execution environment, GUI.Forms additionally supports a high-integrity build configuration with explicit control over external inputs, runtime dependencies, implementation selection and memory provisioning.

## Engineering objectives

The development of GUI.Forms and STXlib is organized around the following properties.

- **Defined behavior.** Operations have specified domains, observable effects and failure semantics. Invalid states are excluded from the representation wherever possible.
- **Memory integrity.** Storage has an identifiable owner, an extent and a lifetime. Access to storage is subject to the validity of all three.
- **State integrity.** The relationships between objects remain consistent across modification, transfer of ownership, reentrant execution and destruction.
- **Determinism.** Operations whose results are specified to be reproducible retain those results across supported implementations, architectures and execution paths.
- **Bounded execution.** Recursion, resource consumption, outstanding work and processing of external data are subject to explicit limits where required by the operation.
- **Fault containment.** The consequences of a failure are defined at the interface through which it can occur. Recovery is permitted where the program can establish a valid continuation.
- **Verifiability.** The implementation permits mechanical examination of its conformance to these properties, including static analysis, exhaustive enumeration, model checking and deductive proof.

## Language design and coding standards

**How much expressive freedom can a software system retain while substantially reducing the number of invalid programs its implementation language permits?**

STXC answers this question in part by distinguishing four kinds of restrictions.

| Restriction | Application in GUI.Forms |
|---|---|
| Constructs excluded from the language subset | An uninitialized local variable, a C-style cast or a switch that omits an enumerated value violates the implementation rules. |
| Constructs permitted only through designated interfaces | A property conversion goes through the common conversion facilities. A call into application code goes through an interface that defines its failure behavior. |
| Constructs whose correctness depends on mechanically established conditions | A property with a dependent range identifies the property that determines its bound. A generated numerical kernel can be examined for every address it will read or write. |
| Constructs requiring an explicit engineering justification | A reference held across a possible reallocation requires an account of why the reference remains valid. A recursive operation identifies the bound on its depth and the stack space it consumes per level. |

Prohibiting recursion entirely is one established approach to stack predictability. STXC permits bounded recursion subject to requirements concerning its maximum depth and stack consumption. A graphical toolkit has intrinsically hierarchical data structures. Menus, documents, visual elements and accessibility objects all admit a natural recursive description.

The distinction between depth and size is important. A menu containing 1,024 items can be shallow. A menu containing only a few items can consist entirely of nested submenus. GUI.Forms limits both dimensions independently. Its [menu validator][menu] carries the depth of the current branch and a count of the items in the entire tree. Only the former determines how many instances of the recursive function can be active at once.

The [STXC rules](../user/reliability-stxc.md) identify the enforcement mechanism for each requirement. [STXC and published standards](../user/reliability-stxc-standards.md) gives the correspondence with the source standards and the reasons for individual departures.

## Lower-diagonal dependency structure

A language restriction governs what a function may do. An architectural restriction governs which parts of the system that function may depend on. GUI.Forms applies both forms of restriction within the implementation of a single library.

The [layer manifest][layers] establishes an order for twelve library layers. Within the core library it establishes a second order for nine areas of the implementation. Presentation values and theme data precede display recording, dispatch and tracking. The control tree, its surface root and its window follow. The style resolver comes last.

The effect of this ordering is visible in a **design structure matrix**. The same areas appear on both axes in the same order. A row identifies the area being examined. A column identifies an area whose types it uses. Read the first nine rows and columns as a square.

![The dependency matrix of GUI.Forms. Most references lie below the diagonal. The resolver uses the theme, tracker, control, surface root and window. The few references in the reverse direction carry an exception identifier.](../user/diagrams/layer-matrix.svg)

### Reading the lower triangle

In a strictly lower-triangular matrix every dependency leads to an earlier area. Following any sequence of dependencies must therefore end. A cycle would require at least one step in the opposite direction.

This gives an engineer two useful ways to read the same figure. Reading **across a row** identifies the definitions needed to understand an implementation. Reading **down a column** identifies the direct users of a definition that may need attention when it changes. The numbers count distinct type names. A type used in a single declaration and a type used in every frame each contribute one.

Consider the relationship between a theme and a control. A theme describes how the appearance of a control depends on its state, its ancestors and the window in which it is presented. It would be natural to implement the entire operation within the theme. Doing so would make the implementation of the theme depend on much of the object hierarchy that already depends on it.

GUI.Forms separates the description of a style from its application. The theme supplies the values and rules. The [resolver][resolver] has access to the theme, the actual control, its ancestry and the presenting window. It is placed after all of them. The breadth of the resolver's responsibilities is visible in its row. The corresponding dependencies are absent from the implementation of the theme.

The dispatcher illustrates a second property of the arrangement. A window can depend on the dispatcher while the dispatcher delivers work to the window. **The direction of execution can change without reversing the direction of the source dependency.** The queue can represent work, cancellation and a request to wake the host without depending on a concrete window or control class.

### Mutual dependencies

Some relationships in a retained graphical system are reciprocal. A surface root manages the control tree. A control must in turn be able to request focus, acquire pointer capture and report a change to the root. The engineering question is how much of the root a control must be permitted to know.

The amber cells identify the exceptions. Each identifier denotes a particular relationship, with a limited set of names or declarations through which it may be expressed.

![The four exceptions visible in the matrix. E7 permits names in theme declarations, E1 connects a control to its root, E2 identifies the presenting window and E3 permits a reference to a rule set.](../user/diagrams/layer-matrix-exceptions.svg)

The distinction between E1 and E7 is instructive. E1 permits a small, specified interface back to the root. E7 permits the public declarations of a theme to name `Control` and `Window`. The implementations that need the definitions of those types reside further down the matrix. A programmer can consequently express the natural relationship between a theme and a control in the public API without introducing the same relationship throughout the implementation.

An entry above the diagonal identifies a departure from the selected order. Whether it closes a cycle depends on the existence of a return path. The return path between the tree and its root is intentional. Its extent is part of the design.

### Preserving the structure

The [layer checker][checker] examines header inclusions and references to types. A forward declaration can remove the need to include a header while retaining a dependency on the type it declares. Examining both forms of reference makes that distinction visible.

The manifest prohibits particular upward references outright, subject to its named exceptions. For example, the tracker stores information about controls without naming the control, surface root, window or resolver types. Adding a member of one of those types to a tracker record would alter the architecture even if it had no immediate effect on the appearance or performance of a program.

For other relationships the [baseline][baseline] records the existing extent of the dependency. The additional three includes shown beside E1 are an example. The ordinary change policy permits the count to fall and rejects an increase. Extending an exception or increasing a recorded limit requires an explicit change to the architectural policy.

The matrix covers the nine ranked areas of core and their relationships with the controls and render libraries. The library order applies more widely. Other areas within core are reported separately. [GUI.Forms layer order](../user/layer-order.md) gives the complete ordering, exceptions and scope of the analysis.

## Correctness by construction

The distinction between detecting an invalid operation during execution and designing an interface through which the operation cannot be expressed in the first place is central to STXC.

| Technique | Engineering purpose |
|---|---|
| Restricted representations | Exclude contradictory combinations of state. |
| Strong types | Prevent interchangeable representations from being used interchangeably when their meanings differ. |
| Explicit conversion semantics | Distinguish conversions that are universally valid from those requiring examination of the value. |
| Ownership types | Encode the right to retain, transfer or release an object. |
| Constrained interfaces | Restrict the operations available on a value according to its lifetime and capabilities. |
| Generated behavioral contracts | Define permissible operations, transitions and failure outcomes from a common declaration. |
| Compile-time evaluation | Establish properties before an executable is produced. |

The property system preserves static type information even in an interface that can be assembled at run time. A compiled property has a declared type. Reading it returns that type. Applying [`as_type`](../user/properties.md#types-and-conversions-as_type) with a supported widening conversion gives the programmer a value of the destination type directly.

When the application obtains a property by name or discovers the destination type at run time, the conversion may have no valid result. The return type expresses that possibility. The same conversion rules serve the C++ application, the binding system and the form reader.

The representation of an operation's result follows the same principle. `Optional` distinguishes the presence of a value from its absence. `OperationResult` distinguishes a successful result from an error. Each represents a choice that would otherwise have to be maintained by agreement between several independent variables.

A [behavioral declaration][windows] extends the principle to sequences of operations. It can specify the states in which an operation is permitted, the transition it performs, and the precedence of failures when several conditions are violated simultaneously. The declaration supplies the common input for interface documentation, argument predicates and generated tests.

## Memory integrity and resource management

### The memory model

Ownership determines who is responsible for releasing storage. A view identifies the portion of that storage available to an operation. The validity of the view also depends on what has happened to the owner since the view was obtained.

An edit to a collection can invalidate an index or a range without releasing any memory. An address sanitizer may still find every byte accessible. In a checked build, a tracked borrow carries the generation of the owner so that the change in the collection's structure is observable. At the language level, accessors such as [`String::view`](../user/membrane-string.md) exclude borrowing from a temporary in the first place.

### The allocator architecture

STXlib's `stx_minmallocpp` retains the thread heaps and size classes of mimalloc. For small allocations it represents the availability of blocks in two bitmaps outside the page. One records space available to the page owner. The other records releases made by other threads.

The representation serves both allocation and validation. A word of the first bitmap describes up to 64 candidates for allocation. The position of a block determines the bits to examine when it is released. The allocator can establish that an address belongs to a live block at the correct boundary without reading through the address.

A write into a released object cannot alter a free-list pointer stored in that object because the representation contains no such pointer. The [allocator article](../user/reliability-memory.md) develops the ownership invariant and the conditions under which it holds across threads.

### Resource provisioning and exhaustion

An application can retain dynamic allocation while imposing an upper bound on the storage available to the allocator. The [fixed-region implementation](strict_forms.md) supplies storage from one region established at startup. Individual allocations and releases continue throughout the life of the application.

The response to exhaustion depends on the operation. A request for content can have a defined failure result. An internal allocation on which the consistency of the interface depends can require termination. Provisioning must account for the peak of simultaneously live allocations, including the period during which a replacement and its predecessor coexist. Resources obtained independently by the host have their own budgets.

## Execution and concurrency

STXlib defines a common policy for thread creation, identity and termination. Its native threads receive a specified stack size, with a default of 4 MiB. A thread that cannot be started for lack of resources reports the failure to its caller. Thread identities are issued once. A thread releases its own records before leaving its entry function.

A wait takes a predicate over the protected state. STXlib evaluates the predicate under the lock before waiting and again after a wake. A timed wait reports expiration only when the deadline has passed and the predicate is still false. The distinction between notification and satisfaction of the condition is expressed once in the implementation of the wait.

### Publication and cancellation

The [window dispatcher](../user/threading.md) separates the publication of a request from the decision to execute it. Execution and cancellation compete for the same pending operation. Once either transition succeeds, the other is excluded. A request to wake the host can serve several published operations.

Shutdown has a related obligation. A producer may be posting work at the instant the window stops accepting it. The dispatcher must account for the request on either side of that transition. A caller receives a refusal, or the accepted operation has a defined disposition.

A handler can also change the state of an object while the function that called it is suspended. GUI.Forms completes the change described by an event before notifying the application. Where execution must continue after the call, a lifetime record permits the caller to determine whether its storage survived. [State and lifecycle](../user/reliability-state.md) distinguishes that question from the current state of the object.

### Bounds on work and elapsed time

The [dispatcher limits][dispatch] distinguish outstanding work from work performed in a single turn. At most 4,096 posted callbacks can wait. A turn takes a snapshot and runs at most 1,024 callbacks. Work posted by one of those callbacks waits for a later turn.

These limits bound the size of the queue and the number of callbacks in a turn. A bound on elapsed time would additionally require bounds on the callbacks themselves, contention, scheduling and any services they invoke. The application and its execution environment determine those quantities.

## Numerical integrity

Reproducing a calculation requires agreement on its input representation, the sequence of operations, the points at which rounding occurs and the treatment of exceptional values. Accuracy is a separate property. Two implementations can meet the same error bound and select different representable results.

STXlib specifies the arithmetic used by its elementary functions. The kernels assume rounding to nearest with ties to even. Subnormal inputs and results are treated as signed zero in software. Implicit contraction and reassociation are disabled. Where a calculation explicitly requires the error of a product, a fused operation or a software decomposition can supply the correction.

The scalar and SIMD implementations share a numerical contract. This permits a change in the number of independent values evaluated by an instruction while preserving the specified result of each evaluation. The implementation can exploit parallel arithmetic without requiring the compiler to relax the floating-point rules.

For binary64 sine, cosine and tangent, the published certificates cover an error of at most 0.51 ulp for arguments from 2⁻²⁷ through 2³² radians in magnitude. The analysis accounts for argument reduction, approximation and rounding. [Reproducible floating point](../user/reliability-math.md) develops the construction and gives the domains of the individual results.

Higher-level calculations also depend on the order in which intermediate results are combined. The [progressively self-sorting Fourier transform](../user/fourier.md) illustrates the relationship between the mathematical decomposition of an operation, the order of arithmetic and the arrangement of data in memory.

## External interfaces and fault containment

A software component inherits assumptions from every facility on which it depends. The [STXlib membrane](../user/reliability.md#the-stxlib-membrane) reduces the number of those assumptions that vary with the operating environment. It supplies common implementations of allocation, synchronization, file operations, stream I/O, text processing and arithmetic. The native hosts retain direct responsibility for windowing, input and accessibility services.

### External data

A bound on the length of a document gives little information about the number of objects needed to represent it. GUI.Forms can assign separate capacities to XML nodes, attributes and decoded text. A document with many small elements and one containing a long text value therefore consume distinguishable resources.

The [I/O implementation](../user/bounded-io.md) accounts for storage throughout a transfer. A producer reserves an outgoing buffer before encoding a message. A receiver that retains a grant continues to occupy part of the receive window until it retires the grant. The transport can report that it has no space available while the application still has a choice about deferring or combining requests.

### Failure semantics

| Condition | Consequence for execution |
|---|---|
| Recoverable operational failure | The operation reports the failure through its declared result or recovery channel. The caller can act on the state specified for that outcome. |
| Violation of a programming contract | A statically excluded operation fails to compile. An interface that defines a refusal for an invalid call returns the specified error. |
| Failure of an internal invariant | Where a valid continuation cannot be established, the implementation records the failure and stops the process. |

The C ABI, operating system callbacks and calls into application code have different means of reporting failure. Their common requirement is to prevent an exception from unwinding through foreign code that has no provision for it. A C ABI operation can return a status. A background operation can carry an exception to its completion handler. An entry from the operating system may have no recovery channel at all.

The [error handling reference](../user/reliability-errors.md) identifies the policy at each boundary. A defined recovery for an operation applies to the state that operation controls. Side effects performed independently by application code remain the responsibility of the application.

## High-integrity configuration

The high-integrity configuration restricts the environment in which the ordinary implementation operates. The build fixes three aspects of the program in advance.

**External inputs and services.** Startup omits automatic requests for a user locale or theme. External drops, frame capture and selected host services are excluded. Clipboard text can be retained explicitly. The automation and audio services are disabled. In the C ABI, unavailable services leave empty slots at their assigned positions.

**Implementation selection.** The build selects a single implementation of the mathematical and CRC-32C operations. This determines the code path available to the installed program independently of runtime processor dispatch.

**Memory provisioning.** XML readers and writers use storage sized in advance. The capacities for forms, controls, locales and dock layouts can be specified separately. A fixed allocation region is an additional choice.

An automatic request removed during compilation and an explicit facility eliminated by the linker have different implications. The first remains absent when an application adds a new call. The second can become reachable again. The [configuration rules][configuration] and [binary inspection procedure](../user/reliability-evidence.md) identify which mechanism applies.

## Verification and mathematical assurance

A property established mathematically at the algorithmic level may still depend upon the correctness of its translation to C++, the compiler's interpretation of arithmetic, the selected implementation and the final executable.

| Method | What it can establish |
|---|---|
| Type-system enforcement | Exclusion of programs that violate the encoded type constraints. |
| Static analysis | Properties of the source under the assumptions and coverage of the analysis. |
| Generated verification | Correspondence between declarations, generated implementations and enumerated obligations. |
| Dynamic instrumentation | Violations encountered during instrumented execution. |
| Exhaustive testing | Behavior across a completely enumerated finite domain. |
| Model checking | Properties of the modeled system over the explored state space and memory model. |
| Deductive proof | Properties following from stated premises, potentially over unbounded domains. |
| Binary inspection | Properties of the compiled and linked artifact, including its dependencies and the presence or absence of selected implementation paths. |

[Why trust GUI.Forms?](../user/why-trust-gui-forms.md) examines the scope and assumptions of individual results. The [model records][runs] associate each concurrency argument with its declaration and source inputs so that a change to either reopens the corresponding obligation.

## Relationship to established assurance standards

| Category | Examples | Relevance to GUI.Forms |
|---|---|---|
| Programming language and coding standards | JSF AV C++, MISRA C++, AUTOSAR C++14, CERT | The restrictions and practices applied to the implementation. |
| Domain-specific software assurance | [DO-178C][air], [IEC 61508][iec] | The relationship between software engineering activities, system requirements, verification and development assurance in regulated environments. |
| Security evaluation and assurance | [Common Criteria][packages], EAL2 through EAL6 | The rigor and coverage of specifications, implementation correspondence, verification and development controls. |

### Display behavior at an application boundary

When several applications share one display, each needs to know which input belongs to it and which version of its data the operator saw. A control can draw the right value and still issue a command to the wrong application. Test the complete exchange, including cases in which no message should be sent.

The [ARINC 661 study](arinc-661.md) follows an imported definition through layer selection, control state and the return of an event to the application. The [OpenBridge study](openbridge.md) examines how a change of presentation affects the interpretation of the same data. ARINC defines the application interface. OpenBridge supplies working components for visual and behavioral comparisons.

For a reproducible result, preserve the source profile, definition and resource versions, ordered application updates, input actions and timing. Record the state and outgoing events at each observation point. A second implementation should be able to replay the sequence without using GUI.Forms to derive the expected answers.

### Common Criteria evaluation assurance levels

The Common Criteria define a security evaluation in terms of a particular target of evaluation and its security requirements. The [assurance packages][packages] provide useful distinctions between the depth of a technical result and the extent of the implementation it covers. The examples below describe engineering practices in GUI.Forms. They establish neither a certification nor a safety integrity level.

**EAL2.** The window interface provides an executable relationship between the functional specification and its tests. The [declaration][windows] identifies permissible operations, state changes and refusals. The generator uses those relationships to produce valid and deliberately invalid sequences. This goes beyond recording the correspondence required for evidence of test coverage (`ATE_COV.1`) for the operations concerned.

**EAL3.** Coverage analysis and basic design testing (`ATE_COV.2` and `ATE_DPT.1`) require an account of what the tests exercise. The [live-surface tests][slot-tests] enumerate every pairing of four ownership states with five operations. They exercise retirement with two different generations in each state. The resulting 24 cases cover that transition table. Concurrent publication of the pixels has a separate model.

**EAL4.** A modular design and an implementation representation (`ADV_TDS.3` and `ADV_IMP.1`) permit a reviewer to trace requirements into the implementation. The layer manifest and the source analysis described above establish which modules may depend on one another. A security evaluation also requires correspondence between those modules and the security functions they implement.

**EAL5.** Semi-formal interface and design specifications (`ADV_FSP.5` and `ADV_TDS.4`) require precision about interactions between components. GUI.Forms expresses selected interfaces in machine-readable declarations, including the precedence of simultaneous errors. The extent of those declarations determines how much of the implementation they describe.

**EAL6.** The [allocator's page proof][page-proof] establishes an ownership invariant over arbitrarily many modeled operations. Its conclusion extends beyond any finite collection of test schedules. A formal security policy model (`ADV_SPM.1`) has a different scope. It must describe the policy enforced by the security functions of the target of evaluation and establish the required correspondence.

[Common Criteria Part 3][requirements] defines the additional obligations concerning the security target, development and delivery, independent testing and vulnerability assessment.

[menu]: https://github.com/malkuth-software/gui_forms/blob/1032b9c71fcffd824f0a2f97a793971e1ed5b032/src/controls/menu/menu_utilities.hpp
[layers]: https://github.com/malkuth-software/gui_forms/blob/1032b9c71fcffd824f0a2f97a793971e1ed5b032/manifests/layers.toml
[resolver]: https://github.com/malkuth-software/gui_forms/blob/1032b9c71fcffd824f0a2f97a793971e1ed5b032/src/core/resolver/theme_resolution.cpp
[checker]: https://github.com/malkuth-software/gui_forms/blob/1032b9c71fcffd824f0a2f97a793971e1ed5b032/tools/check_layers.py
[baseline]: https://github.com/malkuth-software/gui_forms/blob/1032b9c71fcffd824f0a2f97a793971e1ed5b032/manifests/layers_baseline.json
[dispatch]: https://github.com/malkuth-software/gui_forms/blob/1032b9c71fcffd824f0a2f97a793971e1ed5b032/include/gui_forms/dispatcher/types/dispatcher_types.hpp
[slot-tests]: https://github.com/malkuth-software/gui_forms_tests/blob/f66f42f424576d1c62c114d2b4337c2b883d7590/tests/live_surface_slots_tests.cpp
[configuration]: https://github.com/malkuth-software/gui_forms/blob/1032b9c71fcffd824f0a2f97a793971e1ed5b032/cmake/HighIntegrity.cmake
[windows]: https://github.com/malkuth-software/gui_forms/blob/1032b9c71fcffd824f0a2f97a793971e1ed5b032/include/gui_forms/c/gf_abi_windows.ic.toml
[page-proof]: https://github.com/malkuth-software/stxlib/blob/6790bc266c0908b6e8cf8905b5a17984e0b81cc6/proofs/ic/allocator.obligations.json
[runs]: https://github.com/malkuth-software/gui_forms/blob/1032b9c71fcffd824f0a2f97a793971e1ed5b032/tools/ic/model_checks.toml
[air]: https://www.faa.gov/documentLibrary/media/Advisory_Circular/AC_20-115D.pdf
[iec]: https://webstore.iec.ch/en/publication/5517
[packages]: https://www.commoncriteriaportal.org/files/ccfiles/CC2022PART5R1.pdf#page=13
[requirements]: https://www.commoncriteriaportal.org/files/ccfiles/CC2022PART3R1.pdf
