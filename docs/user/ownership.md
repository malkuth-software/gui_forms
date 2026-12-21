# Ownership, borrowing and reclamation

In Windows Forms, `Dispose` destroys a control's handle, but any managed
reference keeps the object, and the garbage collector decides when its
memory goes; a later call on the disposed control throws
`ObjectDisposedException`. In Qt a parent deletes its children, and a raw
pointer to one of them dangles without warning. Neither model says what
a reference still *means* after a callback has rearranged the tree.

Closing a GUI.Forms window can leave an editor alive for another window,
a posted operation waiting for its turn and a client holding a handle to
a control that is already disposed. GUI.Forms answers two questions for
each of them. Who owns the resource, and when does that responsibility
end? And does a reference used for an operation still designate the
object, data or attachment the caller meant? The first decides what
survives a close. The second decides whether an operation acts on the
right thing, which matters even when no memory is released at all: a list
can change order, a control can leave a window and return to the same
parent inside one callback, and a handle can keep its identity after its
payload has gone. Each case needs a different test of validity.

## What a reference preserves

| Reference | What remains available | What can change |
|---|---|---|
| A copied `Control::Ptr` | The control object | Its disposal state, parent, window and eligibility for input |
| A weak reference | A way to acquire a live object if one remains | The last owner can disappear before acquisition |
| A borrowed sequence | The elements for the duration of a valid loan | A structural edit can end the loan in place |
| A queued C ABI invocation | A reference to the target and a callback with a release obligation | Disposal can make invocation ineligible before the queue drains |

![A list in a window, its owner and three other ways to reach it, at four moments. After a handler reorders the list the borrowed view is stale although nothing has been freed; after the last owner is released the weak reference fails; the storage becomes free for the next allocation last.](diagrams/reference-lifetimes.svg)

Pick the weakest reference that still does the job, because every strong
reference is a survivor at close. Moving a selected editor between
windows needs an owner. An action that should disappear with that editor
can keep a weak reference instead. Acquire the object once, at the point
of use, and keep the result for the operation: testing a weak reference
for expiry and later dereferencing a separately saved pointer leaves an
interval in which the object can disappear.

## Borrowing without retaining the tree

A layout operation often needs to know whether a child still belongs to
the parent being arranged. Locking a weak parent reference at every step
would acquire and release an owner per child. The parent is already
available to the operation, so on the owning thread GUI.Forms compares it
against the child's observing parent link instead, and acquires nothing.

That comparison is valid only while the relationship is stable. Calling
application code, releasing an owner or entering a nested event loop can
invalidate it, and a callback can run synchronously on the same thread.
End the walk before that boundary, or keep the objects needed across the
call and establish the relationship again afterwards.

Work that leaves the owning thread cannot borrow at all. Copy a value a
worker needs, or transfer a separately owned snapshot and apply the
result on the owning thread. If the result depends on the contents,
compare the relevant data revision before applying it.

[Checked borrows](reliability-memory.md#borrowing-and-dereferencing)
diagnose stale access through the checked type. A conversion to a plain
span or string view checks the loan once and leaves later reads without
the stamp; in a checked build it is explicit, through
`detail::unchecked_view`. A read-only view also permits the owner to have
other mutable aliases.

## When a callback replaces an attachment

A numeric field can give keyboard focus to its internal editor. During
the focus change an application handler can remove that editor and
attach it again. On return the same field, editor, parent and window can
be present, so even comparing all four addresses misses the intervening
detach.

Addresses cannot see that detach, but the attachment can. Each attached
control has a slot in its surface's tracker, and the slot's generation
advances when the control detaches. GUI.Forms' C ABI focus call,
`gf_controls_table.focus`, records the surface and the slot and
generation of both the field and its target before it requests focus,
and compares them on return. The editor that was removed and put back
holds a new generation, so the call reports the detach even though every
address matches. The call holds both controls, and watches the window
through a window reference that observes closure without keeping the
window open.

| Point in the call | What determines the result |
|---|---|
| Before requesting focus | The field and its effective target are eligible for input and focusable. |
| After the callback | The window is still open and not closing, and both controls hold the same surface, slot and generation as before. Otherwise the call returns `GF_STATUS_INVALID_STATE`. |
| Before returning success | The original target actually holds focus. A validation handler may have kept focus elsewhere. On a refusal the output is left unchanged. |

A refusal means the request did not take effect, and the caller can
issue another against the current attachment. A control that merely
needs to redraw its current contents reads its current state instead.
Keeping that distinction confines attachment checks to operations whose
meaning depends on them.

## Who releases a callback?

A posted callback has two observable outcomes. Its function may run, and
its owner must eventually release the callback data. In GUI.Forms' C ABI
dispatch path the queue holds a reference to the target, so returning the
client's last reference while a post is pending leaves a legitimate
survivor until the queue drains. Each domain accepts at most 4,096
waiting posts; the next returns `GF_STATUS_LIMIT_EXCEEDED`, so a runaway
producer meets a refusal instead of unbounded memory.

| Sequence | Invocation | Release |
|---|---|---|
| Post, return the client reference, drain | The queued call runs while the target is eligible. | The queue releases its callback data and target reference. |
| Post, dispose the target, drain | The disposed target is skipped. | The same release obligations remain. |
| End the sub-surface with the post pending | Pending work is discarded. | Shutdown releases the binding unrun and returns the posted reference. |

An overlay has a different transfer point. Opening an anchored overlay
can run measurement and focus callbacks before the caller receives a
result, so the opening operation keeps responsibility for rollback until
the session is published. After each of those callbacks it checks that
the window and the overlay are still open, so a handler that closes
either one makes the open fail rather than publish an overlay with no
window behind it. If opening fails, nothing stays open and the
caller keeps its callback. After publication the session owns release.
Closing removes that session, and an invocation already running finishes
before the last reference goes.

## How a sub-surface shuts down

A sub-surface has a set of registered objects and two kinds of
outstanding work. A final release on another thread can leave an object
for its owner to destroy. A queued invocation can own a callback and a
reference. Either cleanup can run application code, and that code can
try to create an object or post more work on the sub-surface being
ended. If it could, the walk would never be sure of finishing. GUI.Forms'
registry therefore closes the door first, then releases one item at a
time, outside its lock:

1. Close admission, under the same lock that admits a post. From here
   creating an object or posting work on this sub-surface returns
   `GF_STATUS_INVALID_STATE`, "the sub-surface is stopping".
2. Walk the finite set of slots. Take each remaining payload of the
   domain out of its slot and mark the slot orphaned, so a later lookup
   of that handle reports `GF_STATUS_STALE_HANDLE`. A foreign final
   release can move an unswept payload to the deferred list once.
3. Drain deferred releases.
4. Remove pending posts one at a time. Release each binding without
   invoking it and return its target reference.

Because nothing new can be admitted behind the cursor, each step
only shrinks what is left, and the walk ends. The owner can reuse the
domain slot once the slots, the deferred list and the queue are empty. A client
may still return a stale handle; that remains legal. The order assumes
teardown runs on the owning thread and callbacks return. It covers work
owned by the domain only: it places no time limit on a destructor and
cannot release an owner elsewhere in the application. Releasing a
handle stays legal throughout, so a client that lets go of an object
during the walk is never refused.

## Testing for unintended survivors

An end-of-process leak check cannot tell a control retained for the whole
session from one released on time, so test survivors at each operation's
own boundary. Record a weak reference and an independent destruction
count for each object. Specify the identities allowed to remain after
each operation. Compare that set immediately after the operation, again
after any permitted drain and once more after releasing deliberate owners.

A useful test deliberately creates both a callback that captures its own
control and an external service that retains another control. The
observer must find both, distinguish them from a third control that
expires normally, and observe their destruction once the two retaining
edges are removed. Drop weak probes before comparing allocation totals,
because the shared control block can outlive the object.

See [window release costs](reliability-memory.md#time-spent-releasing-a-window),
[ownership across languages](design-comparison.md#ownership-in-other-languages)
and the [validation records](../dev/roadmap.md#validation-records) for the
tested schedules, failure cases and implementation scope.
