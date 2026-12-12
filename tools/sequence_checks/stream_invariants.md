# Stream storage invariants

The production types are in src/core/collections. The owner of a mutable
sequence serializes access. These proofs assume standard C++ object
lifetimes, the STXlib vector contract, and the call-site locking and
non-reentrancy conditions below. A failed SMT check, unknown answer or
timeout fails prove.sh. The executable checks in check.sh exercise the C++
transitions independently of the arithmetic models.

## Hosted input

The input mutex covers connection, enqueue and flush. The only sink is
HostedChannel::send_some, which consumes a span synchronously and copies
accepted bytes into STXlib's send lanes. It cannot retain a backlog pointer.
The gate rejects nested append, clear and drain while the span is live.
Callers supply disjoint input, and no other operation exposes storage.

The invariant is 0 ≤ head ≤ count ≤ capacity. Empty means both cursors
are zero. On append the live length plus the input must fit the signed
acknowledgement domain. If the tail fits, the new range starts at count.
Otherwise erase_range drops only a retired prefix or a temporary vector
stages the live suffix. A mandatory allocation failure leaves the original
vector alone. An optional request for slack can fall back to compaction.
After space is obtained append_copies needs no allocation. Drain validates
the signed result before adding it to head. A negative or excessive value
changes no cursor, and a complete drain resets both.

window.smt2 proves cursor arithmetic, rebase indexing, growth request
bounds and the movement bound for the ordinary quarter-full compaction
threshold. The movement bound does not apply to forced compaction after
allocation refusal or at the representation limit.

## Splash baker

For N in 1..16 the low N bits of free name exactly the disengaged slots.
The first N minus popcount(free) nibbles of order are distinct indices of
engaged slots, oldest first. All higher bits are zero. This holds initially
with all bits free and order zero. An insertion observes a nonzero mask
and selects its least significant set bit. Because inactive high lanes
have no bits, the selected lane is in range. Its absence from order
follows from the partition. Construction cannot throw. Appending that
index and clearing that bit preserves the partition.

Removal starts only at a valid position. It moves out one record, ends
the moved-from object's lifetime, erases its index and sets exactly that
lane bit. lanes.smt2 checks the word operations for every legal position
and arbitrary order words with a zero unused suffix. Stable erase preserves
distinctness of surviving indices, including at position 15. The only
caller issues unique tickets on the UI thread and refuses counter
exhaustion. Taking a missing or previously consumed ticket changes nothing.

The mutex also covers the worker's transition from waiting to painting
and from painting to finished. No independent atomic lane protocol is
required. A drop stages the refusal first. A displaced snapshot or raster
is destroyed after unlocking. A worker finishes its current job before
shutdown drains abandoned jobs. These are lock and ownership arguments,
not a weak-memory model of the host scheduler.

## Console history

Before full, head is zero and used equals the backing count. Once full,
the backing count stays at Limit, head is in range and used never exceeds
Limit. Each logical element i occupies (head + i) modulo Limit, evaluated
by subtraction before addition. On overflow, Drop positions retire, head
advances by Drop, and the first retired slot becomes the insertion slot.
The other retired entries are reset. The incoming value is constructed
before the operation, and assignments after retirement cannot throw.
history.smt2 checks injectivity, both run boundaries, the replacement
slot and the unchanged physical positions of every survivor. The log
holds its mutex across both runs. The overlay is UI-thread owned.

## Regression checks

stream_tests.cpp compares the window and ticket lanes with a deque,
tests refusal and reentry, checks move-only lifetimes and verifies both
production history bounds. The stale-run subprocess must fail with the
structural-change diagnostic. console_history.cpp exercises the real log
and compares transcript text across the first 200-line retirement.
The consumer suite includes the hosted child and splash baker tests.
