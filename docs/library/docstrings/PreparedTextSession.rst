A worker thread that shapes and lays out one paragraph of text at a time, away from the UI thread, under a revocable authority.

`PreparedTextService::open_session` opens a session over a font bank; the
session starts its own worker thread and registers the bank's fonts there.
The thread that opened it (its executor, normally the UI thread) says which
layout it wants with `desire`, which returns a `LayoutAuthority`; hands the
input over with `submit`; and, after the wake target posts a wake, reads the
state with `inspect_ready` and takes the result with `adopt_ready`. A newer
`desire` revokes the older authority, so a layout made for text the user has
since changed is reported stale and never adopted. Windows Forms measures
and draws text synchronously on the UI thread (`TextRenderer`); this
session exists for documents whose paragraphs are too slow to shape there.

Properties
----------
inspect_ready
    The session's state (`PreparedTextSessionSnapshot`): the slot (`empty`,
    `queued`, `running` or `ready`), the completion status, the authority
    currently desired, and whether the session is closing or joined.
    Reading it clears the pending wake. Throws `std::logic_error` off the
    executor.

Methods
-------
desire
    Declares the layout the executor wants, by key, and writes a fresh
    authority. Every valid call revokes the previous authority, even for an
    equal key. A key from another service, font bank or generation is
    `stale`; one whose font is not in the bank is `incompatible_font`. An
    invalid key leaves the previous authority in place.
submit
    Hands `input` (made by `PreparedTextService::create_input`) to the
    worker under `authority`. On success the input moves into the session
    and the caller's is emptied. The input is kept unchanged when the
    session is `busy` (its one slot is taken), the input is `invalid_input`,
    or the authority or key is no longer the one desired (`stale`).
adopt_ready
    Moves the finished layout into `output` when the slot is ready, the
    work succeeded and `expected` is still the current authority, and
    empties the slot. Answers `pending` before the work is done, the
    work's own failure status, or `stale` when the authority was revoked.
discard_ready
    Drops a finished result and empties the slot. Answers `busy` unless a
    result is ready.
cancel
    Withdraws the desired key, so work in progress completes as canceled
    and a later `submit` is `stale` until the next `desire`.
begin_close
    Starts closing without waiting: revokes the authority, refuses new work
    and forgets the wake target.
join_and_release
    Closes the session, waits for the worker thread to end and releases the
    job and the result. The destructor does the same.

See Also
--------
PreparedTextService : Makes font banks, inputs and the session.
PreparedTextLayout : The finished layout a session hands over.
TextMaskSession : The worker that turns laid-out glyphs into coverage masks.

Notes
-----
Threads: every member belongs to the executor. `desire`, `submit`,
`adopt_ready` and `discard_ready` answer `wrong_executor` from another
thread; `cancel`, `begin_close` and `join_and_release` end the process
there, as a broken calling contract.

The wake target (`PreparedTextWakeTarget`) is called on the worker and may
only post a wake to the executor; the executor then calls `inspect_ready`
and `adopt_ready`. It must outlive the session's `begin_close`.

Memory: the session charges its payload and results to the service's
per-view budget (`PreparedTextService::budget_snapshot`), and a submit that
would exceed it is refused.
