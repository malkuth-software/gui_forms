# Threads and parallel work

A batch of four jobs has two quite different ways to run out of work.
A worker can take the last unclaimed job while every worker is still
busy. The application can use the results only when the last job
**finishes**. STXlib represents those events with separate counters.

## Who takes the last task?

The atomic pool starts with the number of tasks in `remaining`.
Each worker claims one ticket by decrementing that counter. Tickets
count down. The first worker to claim a task gets the last entry in
the table. The worker runs that entry before claiming a second one.

![Two workers claim indices 3, 2, 1 and 0 in descending order. All tasks have owners before the last task finishes.](diagrams/gf-batch.svg)

This ordering has a practical use in the GUI.Forms decoder. If several
tasks need one initial result, the task that produces it can occupy the
last slot. It gets a worker before all the workers can be occupied by
consumers waiting for it. This property concerns the order of claims.
Worker scheduling can still change the order of completion.

## How much synchronization does a batch need?

After its first task each worker can claim a block of indices with a
single atomic subtraction. For *n* tasks and *w* workers the block size
is the ceiling of *n* divided by *8w*, limited to 1 through 256.
For 4,096 tasks and eight workers that gives 64 tasks per full claim.
A worker totals its completions locally and subtracts that count from
`pending` when it has no more work to claim. The last finisher wakes
the waiting caller.

That organization amortizes the shared operations over many tasks.
Smaller units of work give a worker that finishes early another chance
to help. A single very expensive task can still determine the duration
of the entire batch.

## Choose a batch operation

Use `AtomicThreadPool` for independent tasks with a known end. A worker
claims a range of task indices, runs those entries and claims more work
until the batch is complete. A claim assigns work. It gives no protection
to two tasks writing the same output.

| Operation | When to use it | When the call returns |
|---|---|---|
| `run` | Many short tasks on a pool you own. Small batches can run inline. | All entries have run. |
| `run_on_workers` | A few expensive tasks, such as decoding separate images. | Workers have finished. |
| `run_shared` | The caller can do the work if the shared pool is busy. | All entries have run. `false` means no worker dispatch. |
| `run_shared_in_turn` | Waiting for another synchronous batch is worthwhile. | All entries have run. It can fall back to the caller, including when a split batch holds the pool. |
| `begin_shared` | The caller has independent work to overlap. | Check `begun()`. A failed submission ran **zero** entries. |

### Sharing result storage

Give each task its own output range and a non-null `noexcept` entry.
Keep its context alive through completion. An owner using `begin_shared`
can overlap independent work with the batch, then call `finish()` on
the submitting thread before reading the results.

If `begun()` is false, the caller still owns the work. Retrying a
synchronous `run_shared` batch on a false return would execute it twice.
See {src}`include/gui_forms/threading.hpp` for both contracts and
[Threading](threading.md) for publishing the results to the UI.

## Stack size, locks and waits

- **Stack size.** A thread's stack is the size the caller
  states, or 4 MiB, and never the host's default. A size outside 256 KiB to
  1 GiB is refused, and every thread has a guard page below its stack, so an
  overflow traps instead of running into other memory.
- **Mutex ownership.** Locking a `Mutex` the thread already holds,
  or unlocking one it does not hold, fails fast in check builds (Debug and
  sanitizer builds), with a record. Use `RecursiveMutex` when the same thread must acquire a lock recursively.
- **Predicate waits.** Every wait takes a named
  predicate, checked under the lock before every host wait. It cannot
  return on a spurious wake-up, and it reports `timed_out` only once the
  monotonic clock has passed the deadline with the predicate still false.
- **Failure handling.** A host error in a lock, an unlock or a
  wait cannot happen in a correct program, so it is a defect and fails fast
  with the host's code. Running out of resources when starting a thread is
  a result the caller handles.
- **Identity without destructors.** A thread's identity is issued once and
  never reused, and no thread-local storage in STXlib has a destructor, so
  nothing runs at thread exit in an order the host chooses.
- **Thread records end on the thread.** A thread STXlib starts ends its
  per-thread records as the last act of its body, on the thread itself. On
  Windows the release callbacks therefore run outside the loader lock that
  a thread's exit hook holds, which is where cleanup code otherwise
  deadlocks.
- **Cancellation never lands inside a locked section.** On POSIX hosts,
  STXlib holds cancellation off inside its own locked sections; a
  cancellation requested meanwhile takes effect at the next cancellation
  point after the section.

## Runtime limits

- Lock misuse is trapped only in check builds; in a release build it is
  undefined, as with the host's mutex.
- In a browser, threads come from a pool of Web Workers made at start, and
  starting one more than the pool holds fails instead of waiting
  (`thread_pool_limit`).
