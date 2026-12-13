# Memory and the allocator

A document window can give up thousands of controls in a single call.
One editor may have to survive because the application is moving it to
another window. A pending command may still refer to a row that has
moved. A renderer may be the last thread to release a buffer allocated
on the UI thread.

Windows Forms leaves all four cases to the garbage collector and
`Dispose`; a C++ toolkit usually leaves them to `delete` and `malloc`.
Either way one mechanism answers three different questions, and a bug in
one shows up as a symptom of another. GUI.Forms makes the three decisions
independently. **Ownership** determines when an object dies.
**Borrowing** determines how long a piece of that object can be used.
**Allocation** determines when its storage can be handed out again. A
change of row order can end a borrow without killing a single object. A
remote release can end an object's life before its storage becomes
available to the allocating thread. Keeping them apart lets each be
checked on its own terms.

See [Ownership, borrowing and reclamation](ownership.md) for how a loan
ends, when callbacks release their targets and how to test which objects
remain after shutdown. Compare [how desktop toolkits own controls](design-comparison.md#controls-and-events)
and [how languages handle references](design-comparison.md#ownership-in-other-languages).

## The allocator

STXlib's native allocator, `stx_minmallocpp`, takes its architecture
from mimalloc v3. A thread allocates from pages of equal-sized blocks.
The thread that owns the page can satisfy a small request without taking
a lock. Other threads return blocks to that page. The implementation
was written independently for STXlib.

A general-purpose `malloc` trusts the address it is given. A double
release or a foreign pointer corrupts its free list, and the damage
surfaces later, somewhere else. Validating every release, including one
from another thread, usually costs a lock or a search that grows with the
heap. `stx_minmallocpp` validates every release in optimized builds at
a fixed cost, because one representation does both jobs: two bitmaps
describe the blocks on a page, so the allocator can find space, decide
whether a release is admissible and reconcile concurrent releases
without reading a byte of the application payload.

### Two bits per block

![Block 3 passes from held to remote to free. The original free block 6 stays available throughout.](diagrams/gf-remote-release.svg)

The **free** map belongs to the page owner. A summary bit identifies
each word with free space. Selecting a set bit in the summary and then
one in the selected word locates a block. The owner clears its bit and
updates the summary if it took the last available block in that word.

The **remote** map is the return path. Another thread publishes a
release with an atomic fetch-or. Two threads returning different blocks
in the same word preserve each other's updates. The owner collects the
bits, merges them into the free map and accounts for the number it
collected. A release published after collection remains for the next
pass. Only the owner writes the summary, free words and live count.

| Free | Remote | State at a protocol boundary |
|---:|---:|---|
| 0 | 0 | Held by the caller |
| 0 | 1 | Returned remotely, still charged to the page |
| 1 | 0 | Available to the owner |
| 1 | 1 | Conflicting releases. Collection reports an integrity failure. |

For 64 blocks the maps occupy 16 bytes. That is 1.56% of a full page
of 16-byte blocks and 0.098% at 256 bytes, before summary words, page
records, unused capacity and region tables. The metadata sits at the
start of the region, separated from payload by uncommitted guard slices.
A stray write confined to a released block cannot forge a link to the
next block. It can still damage data subsequently placed there.

### What a release can establish

A bad release is dangerous only if the allocator reads or writes
through the bad address. `stx_minmallocpp` decides admissibility from
the address and its own tables first, and touches the block only after:

1. It looks the address up in a directory and a slice table, so a
   foreign address or a metadata address is refused unread.
2. It derives the block index from the page geometry and checks that
   the address is the exact start of that block, so an interior pointer
   is refused. Even an aligned allocation starts at a block boundary,
   because the size class chosen after rounding for alignment preserves
   that property.
3. It checks the block's bits. A second release visible in the same map
   is recognized immediately.

Some conflicts appear only when the owner merges the maps. An overlap, a
return into a freed page or a count smaller than the batch being
collected stops the process with a specific integrity reason. These
tests run in the native allocator even in optimized builds. Once a block
has been issued again, its address alone cannot identify which
allocation a caller had in mind.

### What the proof establishes

The page protocol has a machine-checked inductive proof. For any number
of threads, pages and blocks, take any interleaving of the declared
steps. For every valid block position exactly one of three sets contains
it at a step boundary. It is held, free or remotely returned. Each
nonempty free word is represented in the summary and the counts agree.
Consequently a valid release of a held block succeeds and these steps
cannot reach an integrity stop.

Consider the merge in the figure. The remote bit for block 3 must be
disjoint from the free set. Transferring it adds one available block and
subtracts one from the count still charged to the page. Block 6 cannot
be counted again. The deduction treats membership one bit at a time
and counts as finite sums. Induction extends the result to a sequence
of arbitrary length.

The proof assumes a caller returns a held block once, coherent atomic
storage, linearizable sequentially consistent operations, atomic steps
between the marked boundaries and the contracts of the queues and
abandoned lists. A take selects the lowest bit of a nonzero word.
The deducer checks the source writes against the ownership rules for
the declared steps. It records hashes of the sources and declarations
so a change requires a fresh deduction.

Address classification and the free-run index have separate tests.
A test of the compiled protocol backs the proof: its scheduler runs
56,114 orderings of five two-thread scenarios on one page, with up to
three forced switches, and detects each of four deliberately broken
variants. The scope and
premises are recorded in STXlib's `proofs/REPORT.md` and the step
definitions in `src/state/stx_minmallocpp/page.hpp`.

### Bounds on the work

| Operation | What determines the work |
|---|---|
| Allocate from a ready page | Summary and word selection, bit and count updates. Independent of the number of live objects. |
| Return to another owner | Locate the page and publish a bit. The releasing thread need not take ownership to return a block. |
| Find a contiguous run | A two-level segregated index selects a nonempty size class. Rounding makes every run in that class large enough. No list search. |
| Split or join runs | Boundary tags locate both neighbours. Only adjoining free runs need to be combined. |
| Commit slices | At most one more unit than the whole 16-slice units in the request, plus host work for contiguous uncommitted ranges. A unit holds 1 MiB. |
| Collect idle storage | Work grows with the pages examined. Decommit follows counts of idle units. |

A full page loses its owner. A thread returning a block to an abandoned
page can claim it only if it allocates that size class and holds less
than 4 MiB in the class. A thread devoted to releases can stay out of
page ownership entirely. Heap identities are never reused.

The bounds describe allocator work. Waiting for a lock, retrying after
another thread changes the page and asking the OS for memory can add
elapsed time. Allocation failure returns null at the backend. No
environment variable, timer or application callback changes the policy.
The native implementation uses addresses below 2^48 and excludes
`fork` in a multithreaded process.

The checks cost under a nanosecond per call on small blocks and nothing
on large ones. In STXlib's M4 measurements through `stxlib::memory`, a
request or release cost about 3.7 to 3.8 ns from 16 bytes to 64 KiB in
the size sweep. Unchecked mimalloc 3.6.1 took 3.0 to 3.4 ns for the
smallest blocks, drew level at 1 KiB and fell behind at 8 KiB and above.
Churning 100,000 live blocks cost 16 to 17 ns against about 14 ns for
unchecked mimalloc; there almost every release reclaims a page that an
earlier allocation abandoned as full. These are best-of-seven
measurements from `tests/memory_bench.cpp` on macOS arm64, recorded in
STXlib's `proofs/REPORT.md`. See the
[native allocator comparison](design-comparison.md#native-allocators).

![Nanoseconds per allocate or release for five workloads, STXlib's checked allocator against unchecked mimalloc 3.6.1. STXlib is slower by under a nanosecond on blocks up to 256 bytes, level at 1 KiB, faster on the 256-byte batch and the 4,096-block churn, and slower on the 100,000-block churn.](diagrams/allocator-costs.svg)

## Allocation routes

| Storage | Who provides it |
|---|---|
| A `LibraryAllocated` object, including a control | GUI.Forms routes allocation and release through STXlib. |
| An object created by `make_library_shared` | `LibraryAllocator` allocates the object and its shared control block together. |
| An `stxlib::Buffer<T>` or `stxlib::Vector<T>` | STXlib allocates the elements directly. A buffer has a fixed length. A vector can reserve capacity and keeps it after clearing. |
| A standard container in a statically linked program | The program supplies its allocator unless you select a library allocator or opt in with `gui_forms_use_library_allocator`. |
| Storage inside the C ABI module | The module can use a local replacement for `operator new`. Release handles through the ABI that created them. |
| A sanitizer build | The default STXlib backend uses the host allocator so sanitizers can intercept it. |

A traversal with a known depth reserves its whole work stack before it
starts, so it cannot fail for memory halfway through. The docking layout
reserves its stack at the dock depth limit, and the XML writer and the
form editor reserve theirs once at the document's depth limit. Control
teardown uses a fixed array of 64 frames, the control tree's depth
limit.

For the exact routes, see {src}`include/gui_forms/allocation/library_memory/library_memory.hpp`.
For a fixed allocation budget, see [bounded memory](../dev/strict_forms.md).

## Ownership and lifetimes in GUI.Forms

A parent owns each attached child through a strong reference. The child
observes its parent through a weak reference. Keep a strong reference
when moving a subtree between parents. Use a weak reference when the
work should disappear with the control. Lock it at the point of use and
keep the resulting owner for the duration of the operation.

A successful lock establishes that the object still exists. A disposed
control can still exist, and a live editor can have changed documents.
Code returning from an event should acquire the current selection
again. Code posting work for a particular attachment can use
[Control::begin_invoke](threading.md). Disposing or detaching the
control cancels that post.

### Following the parent link

Calling `parent()` locks the weak parent reference and gives the caller
a strong one. Code walking a long chain of ancestors would otherwise
have to acquire and release an owner at every level. Internal walks
that cannot call application code use a second representation,
`parent_link_`. This is an observing pointer set and cleared with the
parent relationship. The parent owns the child throughout the walk.

A callback changes the choice of pointer. It could detach the child
or release the parent before the walk resumes. Keeping a strong
reference preserves the object across that call. Afterward the walk
still has to establish whether the relationship holds.

## Borrowing and dereferencing

A borrow allows code to work directly on storage owned elsewhere. A
handler can inspect a list of children without copying the list or
extending the lives of all the children; if it needs to keep one child,
it copies that child's owning reference while the view is valid. The
risk is a borrow that outlives its meaning without outliving its memory:
after a reorder the address is still mapped, so AddressSanitizer stays
silent while the view reads a different row. GUI.Forms' checked borrows
catch that case.

![After swapping B and C, the old checked borrow stops on the generation change. A plain span can now read C at B’s former index.](diagrams/gf-loan.svg)

In the ordinary build `BorrowedSpan<T>` is `std::span<const T>`.
The mutable variant is a writable span. Text and pointer borrows are
a string view and a pointer. The sanitizer build enables
`GUI_FORMS_CHECKED_BORROWS` throughout the program. The types differ
between modes, so the library and its clients must agree.

1. **Lend.** The lender supplies a shared record of its generation and
   whether it is alive. A stamp retains that record, the generation at
   lending, the lending site and the thread. The payload remains with
   its owner. An ordinary lender creates the record on first use.
2. **Access.** Checked indexing and iteration validate the stamp.
   Indexing also checks the extent. A borrowed pointer must be nonnull
   to be dereferenced. A stale use stops with the lending site, the
   owner's last change and a stack trace.
3. **Change.** A structural edit advances the generation even when the
   allocation stays put. Editing an element's fields preserves its
   identity. Code reordering elements through mutable iterators must
   call `detail::note_reordered` to report the change shown above.
4. **End.** Destruction marks the shared record dead. A handler's
   call-scoped payload can use a `BorrowScope` that expires on return.
   A saved stamp can still report the error after the payload is gone.

Ordinary views belong to the lending thread. An explicitly cross-thread
lender, such as a live-surface lease, uses an atomic generation and
omits the thread test. The lease still controls when its buffer can be
read or written. Checking a generation cannot synchronize a reader
with a concurrent writer.

### What a read-only view protects

Consider an inspector listing the children of a panel while the user
edits their names. `Control::ChildView` is a borrow of the sequence
of owning pointers. It gives read-only access to the *slots*.
The controls those pointers name remain editable. Renaming a child
preserves the list. Removing a child changes the meaning of the slots
that follow it.

C++ permits a second reference to the panel to make that removal.
In a checked build a later access through the old view reports the
change. An ordinary build gives the caller responsibility for ending
the walk before that happens. Choose the walk by what can run inside it.

| Work | What to retain | What to do after a callback |
|---|---|---|
| Inspect an unchanged list | `children()` | Finish using the view before calling code that can edit the list. |
| Act on one child | A copy from `child_at(i)` | Consult `children_revision()` before relying on the old position. |
| Visit the children present at the start of a layout pass | A snapshot of owning references | Check that each child is still alive, has the same parent and belongs to the same surface. |

The last option copies one pointer per child and temporarily keeps
removed controls alive. It also gives the pass precise semantics.
A newly inserted child cannot slip into the middle of the pass.
See `snapshot_layout_children` and `is_current_layout_child` in
{src}`src/core/control/control/control.cpp`.

The [STXC iteration rule](reliability-stxc.md#memory-and-lifetime)
already rejects a loop that changes the member list it traverses,
including changes through calls it follows in the same class. Its
analysis stops at calls through another object. A view held outside
the loop can also cross an edit. Neither a read-only slot nor a
generation stamp gives the compiler exclusive knowledge of every
reference to its owner.

### Where a span loses the lifetime

```cpp
void inspect(BorrowedSpan<Row> rows) {
    const BorrowedSpan<Row> checked = rows;
    const std::span<const Row> plain = rows;
    // Both point at the same rows. Only checked retains the stamp.
}
```

The implicit conversion validates the borrow **once**, at conversion.
A parameter declared as a plain span can make this conversion invisible
at the call site. A later read through that parameter cannot diagnose a
reorder, a return from the lending call or destruction. Borrowed text
can lose its stamp through a string view in the same way.

Keep the borrowed type through the call chain. For a synchronous routine
that cannot retain the view or change its owner, `detail::unchecked_view`
makes the decision visible. Copy data needed beyond the loan.
See {src}`include/gui_forms/borrow/borrowed_view/borrowed_view.hpp` and
[STXC lifetime rules](reliability-stxc.md#memory-and-lifetime).

## GUI.Forms' internal containers

A standard vector answers one question about a stored index: is it
in range? Whether it still names the same element after an insert is
left to the caller, and its growth policy decides how much memory a
fixed-size plane wastes. GUI.Forms keeps its own state in a small set of
containers in `stx::`, each chosen for one shape of use, over STXlib
storage. The public API still takes and returns standard types.

| Container | Used for | What it guarantees |
|---|---|---|
| `stx::Array<T, N>` | Fixed tables | Inline storage, no allocation, constant initialisers. |
| `stx::Buffer<T>` | Rasters and workspaces | Exactly the live length, fixed at construction. |
| `stx::Vector<T>` | Growing sequences | A position kept between calls fails lookup after a structural edit. |
| `stx::Bounded<T, N>` | Walk stacks with a known depth, such as the dock layout and the form editor | One reservation before the walk, so it cannot fail for memory halfway. |
| `stx::Chunked<T>` | Work lists of unknown length, such as the XML and JSON readers | The first eight entries inline, then fixed blocks; no reference is handed out to go stale. |
| Order-statistic tree | Binding views' slot sequences | Lookup by position in O(log n); nodes are `LibraryAllocated`. |

`stx::Vector` pairs each position with a generation token, as checked
borrows do, but in every build. A structural edit starts a new
generation even when the storage stays in place, so a position kept
across the edit returns nothing instead of a different element. A
refused allocation keeps the old generation, so every position held
before it stays valid. A contiguous append checks capacity for the
whole range before it writes the first element.

Sequence views walk these containers without copying. Taking a prefix
succeeds only if the whole prefix fits; otherwise the view is unchanged.
A block walk visits full blocks and then the remainder once. Comparing
and filling use NEON or SSE2 kernels that never load past the end of
the view, so a vectorised walk at the edge of a mapping cannot fault.
`unchecked_span()` leaves the checks behind, and its name keeps that
choice visible in review. See {src}`src/core/collections/vector.hpp` and
{src}`src/core/collections/sequence_view.hpp`.

## What closing a window releases

![The root and toolbar disappear. An application holding the editor retains its text child. A strong callback capture can hold the editor in a cycle.](diagrams/gf-close.svg)

A request to close can be cancelled. When the application destroys the
window, teardown runs synchronously. The window shuts down presentation
and releases its surface tree while the services needed by that tree
are still available. The surface root stops wake-ups, motion and frame
requests, clears overlays and detaches the subtree before completing
dispatcher shutdown. Detachment must visit even the controls another
owner intends to keep.

**Disposal** ends a component's active life. Control disposal propagates
to children and releases subscriptions. **Destruction** follows the
last owner. A retained object can survive disposal. Releasing a window
and calling dispose on every object it ever contained would have
different effects on an editor that another document will reuse.

The control destructor unlinks children and walks the uniquely owned
branches depth first. It uses an explicit stack of 64 traversal frames.
For a child with another owner it releases the parent link and leaves
the child's own children in place. A wide tree can therefore release
thousands of controls without thousands of nested destructor calls.
The separate disposal walk is recursive within the tree depth limit.

### Which cycles are possible?

A control cannot become its own ancestor. The attachment operation
checks the proposed ancestry before it changes the tree, and an
ordinary parent link contributes nothing to the parent's strong
count. These two rules prevent cycles in the ownership of children.

An editor can still store a callback that captures a strong reference
to the editor itself. The callback keeps the editor alive, so the
editor's destructor never runs to release the callback. A weak capture or an explicit disconnect
breaks that edge. An event published by a long-lived service can also
retain a subscriber without forming a cycle. Tie the connection to an
owner whose disposal is independent of the subscription.

See {src}`src/core/window/lifecycle/window_lifecycle.cpp`,
{src}`src/core/surface_root/lifecycle/surface_root_lifecycle.cpp` and
{src}`src/core/control/control/control.cpp`. The
[comparison grids](design-comparison.md#ownership-in-other-languages)
cover Rust, Swift, C#, Oilpan and MiraclePtr.

## When to reclaim storage

The last use of a value is often known more precisely than the last
use of a whole object. GUI.Forms already takes advantage of that
difference in several places.

| Resource | When new users stop seeing it | When the old storage can go |
|---|---|---|
| Application font | Unload removes the family from lookup. | As soon as the last engine face releases its bytes. |
| Live surface wake list | A writer publishes a replacement snapshot. | Once both reader groups have each been observed empty since retirement. |
| C ABI object | The registry retires the last handle identity. | The owning thread can drop a deferred reference. Other owners may remain. |
| Loop transport clip | The mixer finishes reading the clip. | A command or poll on the control thread reclaims the retired slot. |

A live surface can publish many times between changes to its list of
listeners. Copying that list on every publication would put the cost
on the most frequent operation. Instead, connecting or disconnecting
a listener publishes a new immutable list. Readers register in one
of two groups and verify that the group did not change as they entered.
The writer can publish immediately. A slow reader delays the freeing of
an old list until a later collection opportunity. The two groups need
never be empty at the same instant.

The C ABI has a different constraint. A C# finalizer can release a
`SafeHandle` on a thread that cannot destroy the control. The registry
can invalidate the handle and leave an owning reference for the
correct thread. Conversely, a native subscription can keep a managed
delegate reachable through a `GCHandle`. A delegate capturing its own
wrapper can keep the wrapper, the handle and the subscription alive
together. Disconnecting the subscription releases the managed root.
Waiting for the managed collector cannot remove that root.

See {src}`src/core/live_surface/state/live_surface_wake_list.hpp`,
{src}`src/abi/stable/registry/abi_registry.cpp`,
{src}`bindings/csharp/GuiForms.Interop/Callbacks.cs`,
[application fonts](app-fonts.md) and [audio](audio.md#changing-loops-on-a-musical-boundary).

## Measured costs

These measurements use one M4, macOS arm64, Clang 23.1.7, optimization
level 2, ASan, UBSan and checked borrows. This configuration uses the
host allocator. The figures measure the instrumented code a developer
runs when looking for lifetime errors, not a release build; they are the
price of the checks, paid only where they are switched on.

| Object | Plain | Checked | Increase |
|---|---:|---:|---:|
| Span of 32-bit elements | 16 B | 56 B | 40 B per view |
| Vector of the same elements | 24 B | 48 B | 24 B per lender |

The stamp accounts for the 40 bytes. The first loan from an ordinary
lender also creates a shared 24-byte owner record, plus ownership and
allocation bookkeeping. Copies of the stamp share that record. The
sizes exclude element storage. In this build a base Control occupied
3,120 bytes and a Window 32,648 bytes before separate allocations.

### Cost of an indexed read

A plain span took **0.841 ns** per indexed read and a stamped view
**4.633 ns**, a median of 21 runs each. Both traversed the same 4,096
integers 256 times with a stride of 131 and a changing start. The test
alternated order and verified each sum. Lending was outside the timed
region. The difference of 3.79 ns per read includes the optimizer's
treatment of each loop under instrumentation, and it is steady: no run
of either loop strays more than 0.1 ns from its median, so the cost is a
property of the check, not noise. With checked borrows disabled the
two span types are identical and the difference is zero.

![Nanoseconds per indexed read, 21 runs each: a plain span between 0.82 and 0.86 ns, a checked borrow between 4.58 and 4.72 ns. The medians differ by 3.79 ns.](diagrams/read-cost.svg)

### Time spent releasing a window

![Closing a window: the close request, which the closing handler can cancel; the window leaving its run; then a loop releases the tree one level per frame, each child before its own children, at about one microsecond per control. A block freed on its own thread is reusable at once; one freed from another thread is collected later by the page owner.](diagrams/window-teardown.svg)

| Controls | Last owner, median | Last owner, longest | Root retained, median | Later root release, median |
|---:|---:|---:|---:|---:|
| 66 | 0.063 ms | 0.076 ms | 0.050 ms | 0.012 ms |
| 1,041 | 0.776 ms | 1.380 ms | 0.566 ms | 0.181 ms |
| 4,161 | 4.211 ms | 4.713 ms | 2.601 ms | 1.009 ms |

Release grows in step with the tree, at about one microsecond per
control even with every check on: the largest window measured, 4,161
controls, takes about a quarter of a 60 Hz frame. [About GUI.Forms](about-gui-forms.md#checked-code-not-only-tested-code)
plots these medians against the frame budget.

Each window held a root and 1, 16 or 64 groups of 64 leaf controls.
The timer surrounded destruction of a real Window with its tree
attached, without a native host. It excludes window-manager latency,
close handlers, layout and painting. A weak observer verified when
the root died. Each column summarizes 21 samples after two warm-ups.
The last two columns time separate operations in the retained case.

Keeping the largest tree alive still left 2.60 ms of work on the
window's thread. Delaying just the last release cannot remove the
cost of detaching 4,161 controls. It also keeps at least 12.38 MiB
of control objects alive, before child lists, strings and resources.

Download the {download}`C++ measurement program <../_static/memory-study/study.cpp>`
and {download}`individual samples <../_static/memory-study/results.csv>`.
Build the program against the same configured GUI.Forms library as
the application. In the CSV, negative run numbers are warm-ups.
Read rows give plain and checked nanoseconds per element. Close rows
give the control count, retention flag and two durations in milliseconds.

## Open work

* **Diagnose use after a structural edit at build time.** Track which
  collection supplied each local view and where that view is used
  last. Flag a use reached through a known invalidation, including a
  second name for the same owner. Allow an edit after the last use.
  Updating a child's caption need not invalidate a view of its siblings.

* **Preserve the stamp across APIs.** Require an explicit escape to
  plain spans and string views. Test both conversion operators and
  construction from a contiguous range. A compile test should reject
  passing a tracked view to a plain parameter by accident. Raw pointers
  obtained earlier still require a lifetime rule.
* **Extend survivor testing.** [Survivor tests](ownership.md#testing-for-unintended-survivors)
  cover posted work, subscriptions, deliberate retention and release
  of a complete tree. Apply the same identity checks to other long-lived
  services and managed callbacks. Verify the exact survivors at each
  service’s own shutdown boundary.
* **Limit work in one turn.** Finish thread-affine detachment and
  cancellation before returning control to the application. A proposed
  reclamation queue could release disconnected branches within a time
  budget per turn. Giving the queue one entire root would move the
  pause to a later turn. To bound a batch, the traversal has to be able
  to stop *within* a branch. A single expensive destructor can still
  overrun a time budget. Only resources with thread-independent destructors
  could move to a worker. Measure peak retained bytes and time to final
  release as well as the longest UI pause. A queue would trade memory
  and a longer shutdown interval for shorter pauses.
