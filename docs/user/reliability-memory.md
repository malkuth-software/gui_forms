# Memory and the allocator

Memory errors are the classic way for a long-running program to fail
badly: not at the faulty line, but much later and somewhere else, after
the error has quietly corrupted something another part of the program
relies on. GUI.Forms attacks them from two sides. Its own code gives every
datum an owner and a lifetime and checks the rules mechanically. And
STXlib, underneath, has its own allocator, built so that a memory error in
the program cannot corrupt the allocator, and so that the allocator's own
mistakes, if it had any, would stop the process instead of spreading.

## The allocator

### The usual approach, and how it fails

A Windows Forms application's managed objects live on the .NET
garbage-collected heap, which the program can corrupt only through `unsafe`
code or P/Invoke. Its native parts, and every C++ toolkit, allocate from a
general-purpose allocator. These are tuned first for speed and memory use,
and most of them keep part of their bookkeeping inside the memory they
manage.

- **glibc's malloc** keeps a size header beside every block, and threads
  its free lists through the freed blocks themselves. Its per-thread cache
  detects a second free by a key written into the freed block, which it
  then confirms by a scan; the check is a heuristic, and a key copied into
  application data can match by chance
  ([the glibc patch that hardened it](https://sourceware.org/pipermail/libc-alpha/2021-July/128617.html)).
  Its behavior can be changed from outside the program through tunables
  ([glibc manual](https://sourceware.org/glibc/manual/latest/html_node/Memory-Allocation-Tunables.html)).
- **mimalloc** threads its free lists through free blocks too. Its secure
  modes encode those pointers, validate freed addresses, add guard pages
  and pad blocks to catch overflows and double frees; in its minimal
  secure mode the free-list entries are not encoded, and its README notes
  they can be corrupted by a buffer overflow
  ([mimalloc](https://github.com/microsoft/mimalloc)). Options are read
  from `MIMALLOC_*` environment variables.
- **jemalloc** catches double frees with run-time assertions in debug
  builds; its scan of the thread cache for a repeated pointer has no
  effect unless the library was built with `--enable-debug`. It is
  configured at run time through `MALLOC_CONF` and `/etc/malloc.conf`
  ([jemalloc manual](https://jemalloc.net/jemalloc.3.html)).

How this fails in practice: when the program writes past the end of a
block, or writes to a block it has freed, it overwrites the allocator's
own data. Nothing happens at the faulty line. Many allocations later the
allocator follows a corrupted link, hands out the same memory twice, or
crashes inside `malloc` in an unrelated thread. A double free that the
check misses turns into two owners for one block. The report, if there is
one, points at the allocator, not at the bug. And because behavior can
be changed through the environment, the same binary does not necessarily
run the same way on two machines.

### What STXlib does instead: stx_minmallocpp

stx_minmallocpp is STXlib's own allocator (STXlib
`src/state/stx_minmallocpp/`), the default in every STXlib build except
sanitizer builds, and required by GUI.Forms' high-integrity configuration.
It is inspired by and derived from mimalloc v3, from which it takes its
architecture: thread heaps that allocate without a lock, pages that hold
blocks of one size, the separation of what a page's owner frees from what
other threads free, the rule that a page is owned only while its owner
will use it again, address space reserved in large regions and cut into
slices, and an address map consulted without touching the address. Around
that architecture it was rebuilt for a different priority, integrity
first, and gained the features below. No mimalloc source text is used.

**1. The allocator never reads or writes a block's memory, live or
free.** Every block's state is two bits held outside the pages: *free*
(the owner may hand it out) and *remote* (another thread released it and
the owner has not yet merged it). Both clear means live. All metadata sits
at the start of each region, behind slices that are never committed. A
use-after-free or an overflow in your code can damage your own data, but
it cannot rewrite a free list, because there is none in the blocks to
rewrite.

**2. Every release is checked, in every build.** A release looks up the
address in the directory and the page's slice table, computes the block
index with one multiplication, and checks that the address is exactly the
first byte of a block and that its bit says live. An address that is not
the start of a live block (a double release, a pointer into the middle of
a block, a foreign pointer, an address inside the metadata) is refused
with a result. The refusal reads and writes nothing at or near the address
itself; that is deduced from the source, relative to the premise that the
metadata tables are not the block or its neighbors. Aligned allocation
needs no second mechanism (there is a proof that the class of the size
rounded up to the alignment is always aligned), so there are no interior
pointers to confuse the check.

**3. Contradictions stop the process with a reason.** Some double releases
can only be seen when two threads' releases meet. When the allocator finds
its own bits contradicting each other, it records which contradiction it
found, for a debugger or a core file, and ends the process
(`Integrity` in `page.hpp`): `released_twice` (a free bit and a remote bit
name the same block), `released_into_freed_page` and `live_count` (more
blocks merged than were live). These three are checked in every build. A
fourth, `check`, covers entry and exit conditions in builds with
`STXLIB_STX_MINMALLOCPP_CHECKS`, which the direct tests always use.

**4. Ownership rules that make the protocol provable.** Only a page's
owner writes its free words, its summary and its live count; any other
thread writes only a remote word, with one atomic OR. A full page is given
up at once. A release into an abandoned page claims it only if the
releasing thread is allocating that size class and holds less than 4 MiB
of it, so a thread that only frees owns nothing and takes no lock. Heap
identities are issued once and never reused; heap records are never
unmapped. Each step that touches memory another thread may touch is
marked in the source (`STX_MINMALLOCPP_STEP`), so tools can cut the code
at exactly those points.

**5. Every slow path has a stated bound.** Free runs of slices are filed
in a two-level segregated index (TLSF, implemented from Masmano, Ripoll,
Crespo and Real, ECRTS 2004), so finding a run, splitting it and
coalescing it on release take a fixed number of steps, whatever the
program's history. Memory is decommitted by count, when a unit goes idle
past a limit, not by a timer. The bounds are listed in the source; where a
cost is not constant (the host's own calls, waiting for a lock, a retry
caused by another thread's step on the same page) the source says so.

**6. Nothing outside the program changes it.** No environment variable,
no option, no clock, no entropy, no output, no statistics. Failure to get
memory is a null result at the call and changes nothing else: no `errno`,
no handler, no waiting. Nothing in it can throw or call back, and it calls
no host function that is a cancellation point, so it cannot be unwound or
canceled halfway through a change. Threads may call it during their own
exit and after their exit hook has run. On Windows, once process exit has
begun (when other threads may have been stopped while holding a lock), it
takes no lock at all.

### Why it holds

The decisive property, that concurrent releases never corrupt a page, is
proved as well as tested. STXlib's deducer (`tools/ic_deduce.py`) discharges
this statement: for any number of threads, pages and blocks and any
interleaving, the page protocol never reaches an integrity stop, never
refuses the release of a held block, and keeps its invariant. The
invariant is that the held, free and remote bits partition each word's
blocks, the summary covers every non-zero free word, and the counts
agree. Each step is decided bit by bit and the counters as finite sums.
The proof holds relative to its premises:

- the C++ memory model's coherence;
- each stretch of code between step marks is atomic;
- sequentially consistent operations are linearizable;
- the queue and abandoned-list contracts;
- a caller releases only a block it holds, and only once;
- only a page's owner writes its free words, summary and live count, and
  other threads write only a remote word, by `fetch_or`;
- the take step works on a non-zero word, and takes its lowest bit.

The ownership premise is checked rather than assumed: the deducer matches
every write it finds in the source against the steps the proof covers.
Each deduction records the hashes of its declaration and sources and lapses
when they change.

The proof is backed by tests of the compiled code. A checker turns each
step mark into a scheduler yield and runs every ordering of five
two-thread scenarios on one page, with up to three forced switches, each
ordering in a fresh process: 56,114 orderings, with no failed check, no
wrongly refused release, no deadlock and no page left behind. To show the
checker can see, four deliberately broken protocols were run through it,
and each was caught at one forced switch.

### What it costs

Measured on one machine only (Apple M4, macOS arm64), with
`tests/memory_bench.cpp` through `stxlib::memory`, best of seven, three
runs: between 0.13 and 0.95 of the host `malloc`'s time on every workload,
and nearly flat, about 3.7 to 3.8 ns per allocate or release from 16 bytes
to 64 KiB. Against mimalloc v3.6.1 on the same machine: slower by under a nanosecond per call on blocks up
to 256 bytes (3.7 to 3.8 ns against 3.0 to 3.4) than mimalloc without
release checking, level at 1 KiB, and faster from 8 KiB up, in batches of
4 KiB blocks, at 1 MiB and across threads. Against mimalloc with its own
checking on, it was level on the smallest blocks and faster on everything
else. A churn of 100,000 live blocks remains slower than unchecked
mimalloc (16 to 17 ns against about 14). Measured on macOS only; not on Linux or
Windows (STXlib `proofs/REPORT.md`).

### Limits

- **What it serves.** stx_minmallocpp serves the memory STXlib allocates
  (its containers, text, glyph stores and thread records) and GUI.Forms'
  own types. Whether the `std::` containers and strings get it depends on
  the route ([Reliability by design](reliability.md#what-the-shield-does-not-cover)).
- **Sanitizer builds** use the host allocator, which the sanitizers
  intercept.
- **What is not proved.** The address-identity rule (every address that is
  not a live block's start is refused) is covered by tests, not deduced.
  The free-run index is argued and tested. The proof is of the page
  protocol, relative to the premises above, not of the whole allocator.
- **A stray write still hits something.** The guard slices stop an
  underflow from a region's first page reaching its tables, but a write
  past the end of a region can reach whatever the host mapped next.
- **Unsupported:** `fork` in a multithreaded process (STXlib starts
  children with `posix_spawn`), and addresses above 2^48.

## Ownership and lifetimes in GUI.Forms

GUI.Forms' own code follows the house style's first rule: every datum has
one owner and a lifetime tied to it, ownership moves explicitly and leaves
the former owner empty, and observing links do not own. A borrow refuses
temporaries, a loop never changes the list it walks, recursion over
runtime-shaped data checks its depth first, and a borrowed view is checked
against its owner's generation in the sanitizer tree. Each of these rules,
with the check that enforces it, is in
[STXC rules](reliability-stxc.md#memory-and-lifetime).

### Internal arrays and vectors

A fixed table, such as the stock control anatomy, stores its elements
inside an `stx::Array<T, N>`. A local table has automatic storage and a
constant table can live in read-only program data. Neither needs an
allocator. `Placement::heap` puts the elements in one owned allocation.
A shaped array stores its last axis contiguously. For example, a 2 by 3
by 5 table has six rows of five and a stride of fifteen between planes.

For a numeric plane with dimensions known at run time, `stx::Buffer<T>`
requests exactly the live bytes through `stxlib::Buffer<T>`. The rectangle
factory checks the row and column product before multiplication. The
allocation checks the byte product and zeroes the storage. An empty
buffer allocates nothing.

For a walk with a proved bound, `stx::Bounded<T, N>` holds value records
inline. A runtime bound obtains its slots once through STXlib's vector.
The logical limit stays fixed even if STXlib rounds capacity up. Only the
occupied prefix is readable. The bulk writer checks the whole input once
and writes into the unused suffix. A failed check or a throwing transform
publishes no elements. Success invalidates earlier loans. The owner is
single-threaded and rejects nested writes. Clearing keeps the storage.

For an unknown number of pending items, `stx::Chunked<T>` keeps eight
slots inline. Each subsequent block includes both links within a default
4096-byte budget. STXlib's vocabulary allocator acquires and releases
each block. A refused append preserves the argument and all prior items.
Popping a resource-owning item ends its lifetime in the block. Clearing
destroys live resources and keeps the blocks for reuse until destruction.
A walk consumes the newest item first. For eligible value records,
`flatten()` copies the live prefix of each block once, in insertion order,
into a separate STXlib vector. Both owners occupy memory during the copy.

The order-statistic tree uses `LibraryAllocated` for nodes and
`LibraryAllocator` for entry, child, summary, index and temporary arrays.
These use the GUI.Forms allocation observer and STXlib backing allocator
even in a program that supplies global operator new. Direct STXlib
vocabulary allocations use STXlib's own refusal and accounting hooks.

The hosted input backlog uses a contiguous `stx::StreamWindow` of bytes.
A partial send advances its head by the acknowledged amount. A blocked
send leaves the remaining bytes in place. The channel copies into STXlib
send lanes during the call, and the backlog cannot change while the
channel holds the run. The window reuses retired space by compacting
when tail space runs out. It can ask for extra slack first when little
has retired. If that allocation fails, a fitting write still compacts.

The splash baker keeps four waiting jobs and eight completed results in
inline `stx::TicketLanes`. The existing baker mutex protects both sets,
the active ticket and shutdown. Removing a result out of order shifts
only the packed lane indices. The separate list of refused tickets can
still grow through STXlib. A refusal is recorded before a job is evicted.

The console's `stx::HistoryRing` reserves its backing store on the first
append. It retires the oldest 200 of 2,000 transcript lines on overflow,
and one of 400 lines in the overlay. Surviving records keep their slots.
A reader walks at most two consecutive runs, oldest first. A successful
append invalidates both borrowed runs. These storage guarantees concern
the container. A record's own strings and nested containers can allocate
independently.

A growable `stx::Vector<T>` delegates element storage to `stxlib::Vector<T>`.
STXlib checks growth and byte counts, allocates the replacement through
its vocabulary allocator and releases the old block through the same
allocator. The GUI.Forms module's choice of global operator new has no
effect on that route. In a sanitizer build STXlib uses its host backend.
A growable buffer can reserve more than its live length. Clearing it ends
the live elements and keeps capacity. Releasing it returns the block.

For a known contiguous input, `append` checks growth once for the whole
range. STXlib copies an aliased source while its storage is still live.
An empty append or a refused allocation preserves positions. A successful
nonempty append invalidates them. The throwing adapters translate an
allocation refusal to `std::bad_alloc`. If a copy constructor can throw,
`append_or_throw` first makes a separate value and then moves it into the
owner. A stack walk checks `!empty()` before `take_last()`, which moves the
last element out and ends its lifetime in the owner.

A walk sees only the live elements. A reader can take a prefix or split
at a boundary, including either end. A request beyond the end fails
before the cursor moves. A block walk visits each complete block and
then the remaining elements once. Neighbours of an empty or single
element sequence form no pairs. The fixed inline array borrows for the
lifetime of the object. It has no run-time lender record.

A growable owner lends a checked view in a checked build. Structural
changes end the loan even when the buffer stays at the same address.
An explicit `unchecked_span()` at a synchronous kernel or API boundary
drops this check. The recipient must finish before mutation or destruction.
For a position retained between calls, the owner issues an index and a
shared generation token. The first position in a generation allocates
that token with GUI.Forms' library allocator. Holding a position keeps
only the token alive. After a structural edit or move, lookup refuses the
old token. After reordering through a mutable walk, the caller must call
`note_reordered()` before observing positions again.

The implementations live in `src/core/collections`. The checks in
`tools/sequence_checks` exercise the cursor laws, storage changes and
platform kernels. The allocator's page proof above covers its own
protocol. These container checks have a separate, bounded scope.

The arithmetic checks in `tools/sequence_checks/bounds.smt2` model the
maximum representable size as a positive integer. Each query asks for
a counterexample to a bound before the corresponding C++ operation.
For a run of length n and block width w, write n = qw + r with r less
than w. Every full step ends at or before qw. The tail begins at qw and
has exactly r elements. This applies to both the four-register loop and
its one-register remainder. The model assumes a valid live range. It
does not verify pointer provenance, borrowing discipline or generated
machine code.

Fill and equality use ordinary C++ during constant evaluation. At run
time the kernels select AArch64 NEON or x86 SSE2 at compile time, with
a portable loop on other targets. Each load fits entirely in the live
range. Integer byte comparison requires a unique object representation.
Floating equality compares values, including signed zeros and NaNs.
The native comparison tests up to 64 bytes first. Longer inputs then
use runs of at most 2,048 bytes. The next run begins only after every
lane in the previous run compares equal. A short final run stays inside
the live range even when its length is less than one register.
The short fill path takes a copy of a numeric value before the first
store so the value can come from the destination. General element types
retain their own assignment and short-circuit comparison semantics.
