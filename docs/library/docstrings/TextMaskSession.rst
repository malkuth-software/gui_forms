A worker thread that turns UTF-8 text into a grayscale or monochrome coverage mask, with a cache, for one executor thread.

`TextMaskService::open_session` opens a session; the thread that opened it
is its executor. `lookup` answers at once from the session's cache.
`submit` queues a request and returns its ID; the worker shapes, wraps and
rasterizes the text with the given font bank, posts a wake, and the executor
takes the finished `TextMaskLease` with `take`. A lease holds the coverage
bytes, the lines and the metrics and keeps them alive while copied. Windows
Forms draws text synchronously through `TextRenderer` or GDI+; a mask from
this session is drawn later as an image of coverage.

Properties
----------
snapshot
    The state of the session's nine request slots (`empty`, `dispatched`,
    `queued`, `running`, `completed`, `retiring`), with counts of each and
    whether the session is closing or joined. Reading it clears the pending
    wake. Throws `std::logic_error` off the executor.

Methods
-------
lookup
    Answers a request from the cache only: `success` with the lease in
    `output`, or `cache_miss`. The request is validated and normalized as
    for `submit`; a font bank the session does not know, or a face index
    past the bank's faces, is `invalid_input`. A failure leaves `output`
    unchanged.
submit
    Queues a request and writes its ID. A request the cache answers
    completes at once. At most one request runs and eight wait; beyond that,
    or with no free slot, it answers `busy`. Budget refusals answer
    `limit_exceeded` with the limit that was reached, and the slot is freed.
    The request's UTF-8 is copied, so it need survive only the call.
take
    Hands over a completed request: its result status, and on success the
    lease in `output`, and frees the slot. Answers `pending` before it
    completes, `cancelled` while it is being retired, and `stale` for an
    unknown ID. A failed completion taken this way frees its slot and leaves
    `output` as it was.
discard
    Drops a request and returns the status `cancel` gives.
cancel
    Withdraws a request. A waiting or completed request is freed at once
    (`released`); a running one is marked retiring and freed when the worker
    finishes it (`pending_retirement`). `stale` for an unknown ID.
begin_close
    Starts closing without waiting: new requests answer `closing`.
join_and_release
    Closes the session, waits for the worker thread to end and releases
    its slots. Afterwards requests answer `closed`. The destructor joins
    too.

See Also
--------
TextMaskService : Makes font banks and opens sessions.
TextMaskLease : A finished mask: coverage, lines and metrics.
PreparedTextSession : The worker that prepares paragraph layouts.

Notes
-----
Threads: every member belongs to the executor. `lookup`, `submit`, `take`,
`discard` and `cancel` answer `wrong_executor` from another thread;
`snapshot`, `clear_cache`, `begin_close` and `join_and_release` throw
`std::logic_error`. The wake target given to `open_session` is called on the
worker, may only post a wake, and must outlive `join_and_release`.

Memory: every byte and object the session holds (text, metadata, coverage,
shaping payload, workspace, masks, keys, cache records, slots) is charged to
the service's budget, which `TextMaskService::budget_snapshot` reports.
