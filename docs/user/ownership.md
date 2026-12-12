# Ownership, borrowing and reclamation

Closing a window can leave an editor alive for another window, a posted
operation waiting for its turn and a client holding a handle to a control
that has already been disposed. Which of these objects should still exist?

An application answers that question by deciding who owns each resource
and when that responsibility ends. GUI.Forms has to preserve a second
property throughout the exchange. A reference used to perform an operation
must still designate the object, data or attachment the caller meant.

A list can change order without releasing any memory. A control can leave
a window and return to the same parent during a single callback. A handle
can retain its identity after its payload has gone. Each case calls for a
different test of validity.

## What a reference preserves

| Reference | What remains available | What can change |
|---|---|---|
| A copied `Control::Ptr` | The control object | Its disposal state, parent, window and eligibility for input |
| A weak reference | A way to acquire a live object if one remains | The last owner can disappear before acquisition |
| A borrowed sequence | The elements for the duration of a valid loan | A structural edit can end the loan in place |
| An internal vector position | An index and a token identifying one generation | The vector can release every element while the token survives |
| A queued C ABI invocation | A reference to the target and a callback with a release obligation | Disposal can make invocation ineligible before the queue drains |

For example, moving a selected editor between windows requires an owner.
An action that should disappear with that editor can keep a weak reference
instead. Acquire the object once at the point of use. Testing a weak
reference for expiry and later dereferencing a separately saved pointer
leaves an interval in which the object can disappear.

## Borrowing without retaining the tree

A layout operation often needs to know whether a child still belongs to
the parent being arranged. The parent is already available to the
operation. On the owning thread, a comparison against the child's
observing parent link can answer the question without acquiring another
strong reference at every step.

The comparison and its use must both occur while the relationship is
stable. Calling application code, releasing an owner or entering a nested
event loop can invalidate it. End the walk before that boundary, or keep
the objects needed across the call and reestablish the relationship
afterward. A callback can run synchronously on the same thread.

The same reasoning applies to a sequence. In the view-based container
implementation, a contiguous append checks capacity for the range before
it writes. A refused allocation preserves existing positions. A successful
nonempty append ends the previous generation, even when the allocation
stays at the same address. A block walk can then process complete blocks
and one tail within the live extent.

A position kept between calls lets the vector answer whether an index
still belongs to that generation. The pointer returned by a successful
lookup is itself a borrow. The next structural edit can invalidate it.
Copy a value needed by a worker, or transfer a separately owned snapshot
and apply the result on the owning thread. If the result depends on the
contents, compare the relevant data revision before applying it.

[Checked borrows](reliability-memory.md#borrowing-and-dereferencing)
diagnose stale access through the checked type. An implicit conversion
to a plain span or string view checks the loan at conversion and leaves
later reads without the stamp. A read-only view also permits the owner
to have other mutable aliases.

## When a callback replaces an attachment

A numeric field can give keyboard focus to its internal editor. During
the focus change an application handler can remove that editor and attach
it again. The same field, editor, parent and window can be present on
return. Even comparing all four addresses misses the intervening detach.

The C ABI focus guard in the ownership study records the original surface
and the tracker slot and generation of both controls. The call already
holds the controls. A separate window reference observes closure without
keeping the window open.

| Point in the call | What determines the result |
|---|---|
| Before requesting focus | The field and its effective target are eligible for input. Record both attachments. |
| After the callback | The window still admits the operation, both controls are alive, and their surface and slot generations still match. |
| Before returning success | The original target actually holds focus. A validation handler may have kept focus elsewhere. |

A changed attachment invalidates the result of this request. The caller
can issue another request against the replacement. A control that merely
needs to redraw its current contents can instead read its current state.
This distinction keeps attachment tracking local to operations whose
meaning depends on continuity.

## Who releases a callback?

A posted callback has two observable outcomes. Its function may run,
and its owner must eventually release the callback data. In the C ABI
dispatch path, the queue holds a target reference. Returning the
client's last reference while a post is pending can therefore leave a
legitimate survivor.

| Sequence | Invocation | Release |
|---|---|---|
| Post, return the client reference, drain | The queued call can run while the target is eligible. | The queue releases its callback data and target reference. |
| Post, dispose the target, drain | The disposed target is skipped. | The same release obligations remain. |
| Shut down with the post pending | Pending work is discarded. | Shutdown releases the binding and returns the posted reference. |

An overlay has a different transfer point. Opening it can run measurement
and focus callbacks before the caller receives a result. In the ownership
study, the opening operation retains responsibility for rollback while it
establishes the close listener. If opening fails, the caller keeps its
callback. After publication the session owns release. Closing removes
that particular session, and a call already in progress can finish before
the last reference goes away.

## Why a shutdown drain can finish

A sub-surface has a set of registered objects and two kinds of outstanding
work. A final release on another thread can leave an object for its owner
to destroy. A queued invocation can also own a callback and a reference.
Either cleanup path can run application code.

The registry implementation evaluated in the study closes the domain to
creation and posting under the same lock used to admit work. Clients
can still return existing handles. The owner then proceeds in order.

1. Walk the finite set of slots. Take each remaining payload out of its
   slot. A foreign final release can move an unswept payload to the
   deferred list once. Nothing can install a replacement behind the cursor.
2. Drain deferred releases. After the sweep, surviving handle identities
   have no payload that a subsequent release could put back on this list.
3. Remove pending bindings one at a time. Release each outside the lock
   without invoking its work. Return its target reference. No further
   post can enter the domain.

The owner can reuse the domain slot after both queues are empty. A client
may still need to release a stale handle. The argument assumes teardown
runs on its owner and callbacks return. It establishes progress for work
owned by the domain. It places no time limit on a destructor and cannot
release an independent owner elsewhere in the application.

## Testing for unintended survivors

Record a weak reference and an independent destruction count for each
object. Specify the identities allowed to remain after each operation.
Compare that set immediately after the operation, again after any permitted
drain and once more after releasing deliberate owners. An end-of-process
check alone can miss a control retained for the entire session.

A useful test deliberately creates both a callback that captures its own
control and an external service that retains another control. The observer
must find both, distinguish them from a third control that expires normally,
and observe their destruction once the two retaining edges are removed.
Drop weak probes before comparing allocation totals because the shared
control block can outlive the object.

See [window release costs](reliability-memory.md#time-spent-releasing-a-window),
[ownership across languages](design-comparison.md#ownership-in-other-languages)
and the [validation records](../dev/roadmap.md#validation-records) for the
tested schedules, failure cases and implementation scope.
