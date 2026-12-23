(managed-threads)=
# STXlib ManagedThread

Content a program writes for GUI.Forms (a sub-surface's content, a content
surface's program) runs on an STXlib `ManagedThread`: a thread that STXlib
can always let go of, and take back at its next safe point. A
process-wide supervisor, which content cannot lock, watches every run. A
run that does not honor a stop within its grace, or misses its deadline
or heartbeat, is condemned: its owner lets go of it at once, and the run
is taken to its root, with its memory, handles and locks reclaimed, at
the first safe point it reaches. The process goes on. Windows Forms has
no counterpart: a hung `BackgroundWorker` or `Thread` can only be left
running or the process ended, and `Thread.Abort`, which unwound a thread
at any instruction, is gone from .NET.

## The rules

- **Two kinds of thread, no third.** Content runs on a ManagedThread or on
  a GUI.Forms thread (`ContentExecution`, `content_execution.hpp`). The
  content's type says which (`SubSurfaceContent::execution`,
  `ContentProgram::execution`). The default, and the only choice for code
  GUI.Forms did not write, is a ManagedThread:
  `ContentExecution::gui_forms_thread` takes a key only GUI.Forms' sources
  can name, and the value is not transferable: content that returns the
  execution of a GUI.Forms content from its own `execution()` still runs
  on a ManagedThread, because the runner also asks the content itself,
  privately, whether it is GUI.Forms' own. C and C# content always runs
  on a ManagedThread.
- **A stop kills; the run goes at a safe point.** A stop that a
  ManagedThread's content does not honor within the termination grace
  kills it: the owner's state becomes `killed` (`SubSurfaceState::killed`,
  `ContentSurfaceStatus::killed`, `ContentWorkerState::killed`) and its
  channel is revoked at once. The run itself is taken to its root only at
  a safe point, never at an arbitrary instruction:
  - parked in an STXlib wait (a `ConditionVariable`, a `Mutex` or
    `RobustMutex` it waits for, `stxlib::sleep_for`);
  - inside a system call STXlib makes for it (a read or write on an
    STXlib file, pipe or socket, a blocking I/O wait): the call is
    interrupted, or its late return lands in the root;
  - at `ManagedThread::heartbeat()` or `ManagedThread::stop_point()`;
  - in content compiled under the safe-point profile, at any of its polls
    ([The safe-point profile](#the-safe-point-profile)).

  A run condemned anywhere else (computing, inside a host call STXlib did
  not make, holding a `Mutex`) is abandoned at once: its run state is
  `abandoned_unsafe`, with the program counter and a stack sample, and its
  root reclaims it when it reaches a safe point or returns. A run held in
  a safe region past `kill_limit` is `unkillable_abandoned`, reclaimed the
  same way. The skipped frames are not unwound, so their destructors do
  not run. A GUI.Forms thread is abandoned at the grace instead.
- **What is never cut.** A run is never taken while it holds a `Mutex`,
  inside STXlib's critical steps (opening a handle and recording it,
  taking a `RobustMutex` and registering it), or while it holds a lock
  that STXlib does not own but is told about: GUI.Forms counts Skia's
  internal locks this way (`stxlib::ForeignLockScope`).
- **Budgets.** `ContentBudget` gives a run a `deadline` (from its start)
  and a `heartbeat` (the longest between heartbeats). Each turn of a
  sub-surface's loop is a heartbeat; an idle loop beats at half the budget
  while it waits. A program's frames and `ContentFrameSink::heartbeat` are
  its heartbeats. A run past either budget is killed, as by a stop.
- **Crashes stay in the run, and are abandoned.** An access violation, an
  illegal instruction or a division trap on a ManagedThread ends it as
  `crashed` (`SubSurfaceState::crashed`, `ContentSurfaceStatus::crashed`);
  `failure()` names it and the process goes on. A fault is no safe point:
  the faulting frame may be in code that is not the content's own (the C
  library, a driver) and may hold its locks, so the run is never unwound.
  Its STXlib locks are broken and let go on its own thread, its run state
  is `crashed_abandoned`, and the thread is parked for the life of the
  process; its arena and its slot are not reclaimed. A fault inside
  STXlib's own critical step ends the process.
- **What is reclaimed.** Each run allocates from its own arena while it
  runs, so the kill returns every block at once. Files, pipes, sockets and
  page mappings it opened are closed: each is recorded in the run's ledger
  in the same critical step that opens it, and an open the full ledger
  cannot record is closed again and fails with
  `stxlib::ErrorKind::limit_exceeded`. STXlib locks it held are broken and
  let go: the next thread to take one succeeds and its lock reports torn
  (`ScopedLock::torn()`, `RobustLock::torn()`), and so does every later
  one until a holder calls `mark_consistent()`. Only a taker that declares
  it cannot recover, `ScopedLock(mutex, stxlib::fail_if_torn)`, fails
  fast.
- **What leaves a run is the process heap's.** Callbacks posted to a
  window, published frames and semantics, and the dispatcher of a
  sub-surface's root are allocated from the process heap
  (`stxlib::ProcessHeapScope`), so they outlive a kill.
- **Process scope.** What GUI.Forms fills and keeps past the run that
  fills it (font, glyph, theme and icon caches, the C ABI's handle
  registry, every `ProcessStatic`) is allocated from the process heap
  even when a ManagedThread fills it. The scope is part of the call that
  allocates: a `ProcessStatic` is built inside a
  `detail::ProcessMemoryScope`, a process structure is locked with
  `detail::ProcessLock` (a lock that opens the scope for its held span, so
  the structure's values and their own allocations are covered),
  `detail::make_process_shared` makes a whole shared object in it, and
  `ProcessAllocator` (`ProcessVector`, `ProcessString`, ...) gives a
  container process storage wherever it grows.
  `detail::library_allocate(size, alignment, MemoryScope::process)` is the
  raw form.
- **Handles of a killed run.** Content on a ManagedThread, in C or C++,
  owns the GUI.Drawing handles its thread makes, whether it is a
  sub-surface's content or a content program; a sub-surface built through
  the C ABI also owns the objects its thread makes. When the run is killed,
  crashes or is let go, those handles answer `GD_ERROR_STALE_HANDLE` and
  `GF_STATUS_STALE_HANDLE`; the objects behind them are not destroyed,
  since their memory goes with the run's arena. When the run ends by
  itself, a sub-surface's objects are destroyed on its thread, and
  GUI.Drawing handles stay valid until they are released.
- **Out of scope.** A ManagedThread guards against content that hangs,
  spins or faults, not against content that writes where it must not. A
  host lock it takes outside STXlib (a `std::mutex`, a lock inside a
  library) is invisible to it: a run abandoned while it holds one keeps
  it until the run reaches a safe point.
- **A drawing object a run changes is outside it.** A GUI.Drawing object
  made on another thread keeps its handle when the run is killed, but what
  the run added to it (the commands it recorded) may be in the run's arena.
  Give a run its own recorder.
- **A crash while a bundled font loads is outside it.** A kill waits for
  the load to finish; a crash inside it leaves the load unfinished, and a
  later request for that face, or for its group in the font pack, waits
  for it.
- **Raw frame channels are outside it.** `open_content` and
  `ContentTextEditor::open_frames` only receive frames from your own
  threads; GUI.Forms runs none of your code there
  ([Raw frame channels](content-surfaces.md#raw-frame-channels)).

## The safe-point profile

Content that computes without calling STXlib reaches no safe point of the
list above, so a kill abandons it. The safe-point profile compiles safe
points into the content itself: an LLVM pass plugin adds polls, each a load
of a thread-local word and a branch predicted not taken, so a condemned run
goes to its root from inside its own loops. A poll is not a heartbeat: it
lets a kill happen, and the budgets still need their beats.

**Opting in.** Build STXlib with `-DSTXLIB_MANAGED_SAFEPOINTS=ON` (it
builds the plugin against the LLVM of the build's clang), then name each
content target:

```cmake
stxlib_managed_profile(my_content)
```

`stxlib_managed_profile` adds `-fpass-plugin=` and
`STXLIB_MANAGED_PROFILE=1` to the target. Without a plugin it says so and
builds the target uninstrumented. The profile needs clang (not clang-cl)
and `-fno-exceptions`; there is no Windows plugin, so Windows content runs
uninstrumented.

**What is covered,** in every function of a profiled target, template
instantiations, inline functions and lambdas included:

| Site | What the profile compiles in |
|---|---|
| a loop with an unknown or large trip count | a poll per iteration, or per strip of iterations when the loop is a simple counted one (no branch is added inside the strip) |
| a small bounded loop | nothing; its work counts toward the loop around it |
| nested loops | a poll in each loop whose inner work would exceed the interval |
| a function that calls (recursion included) | a poll at its entry |
| a call to code the profile did not compile (a library, the host, a function pointer whose target is outside the target's instrumented code) | the run's foreign depth raised for the call, a poll after it returns |
| a host lock taken through `pthread_mutex_lock`, `std::mutex`, `EnterCriticalSection`, SRW locks, `os_unfair_lock` | counted while held, so no poll acts then |

A poll acts only when the run is condemned, outside every foreign call and
outside STXlib's critical steps; otherwise it does nothing.

**What is not covered.** Code the profile did not compile (the C and C++
libraries, the host's libraries, a GUI.Forms or other library target not
named to `stxlib_managed_profile`) runs at a raised foreign depth: a kill
while it runs is the bounded abandon, as before, and the run goes at the
first poll after the call returns. A profiled callback that such code
calls back runs at the raised depth too, so no poll inside it acts until
the outer call returns. Inline assembly has no polls. A host lock taken any
other way than the calls above is invisible to the profile, as it is to
the ManagedThread.

**Boundaries.** Mark a function whose body must never be cut (it leaves
shared state half written between two of its own loops) with
`STXLIB_MANAGED_BOUNDARY` from `stxlib/managed_thread.hpp`. The profile
compiles nothing into it, never inlines it, and runs every call to it at a
raised foreign depth: a kill inside it is the bounded abandon, and the run
goes at the first poll after it returns.

**Checking.** STXC's `managed-profile` pass reads the profiled units as
source and reports each site reachable from a ManagedThread entry where the
profile cannot prove a safe point: a call into project code no profiled
unit defines, a virtual call that may reach one, a call through a function
pointer, a profiled callback passed to foreign code, the address of an
inline function, inline assembly, `setjmp` and `longjmp`, and a profiled
unit built with exceptions. A boundary ends the walk.

| Need | Windows Forms | GUI.Forms |
|---|---|---|
| Stop a computing loop that never checks a flag | none (`Thread.Abort` is gone) | the safe-point profile: the run goes at the loop's next poll |
| Keep a region from being cut | `Thread.BeginCriticalRegion` (advisory) | `STXLIB_MANAGED_BOUNDARY` |

## Diagnostics

`SubSurfaceHost::managed_diagnostics()` and
`ContentSurface::managed_diagnostics()` return the supervisor's record
(`stxlib::ManagedThreadDiagnostics`): state and reason, start, last
heartbeat and end times, CPU time, the program counter and a sample of
return addresses at the preempt or crash, arena use, handles held and
closed and refused, locks broken, the crash code and address, the times a
suspended thread failed to resume (Windows), and the blocking calls that
overran their budget. After a stop they read the last run's record.
C programs read the same as `gf_managed_diagnostics` through
`subsurfaces.managed_diagnostics` and `content.program_diagnostics` (C ABI
1.12).

## The range

`Application::create` reserves one fixed address range for every
ManagedThread at the program's start (`stxlib::instantiate_managed_threads`,
in the build's shape: `STXLIB_MANAGED_THREAD_SLOTS` slots of
`STXLIB_MANAGED_THREAD_SLOT_MIB` MiB; 64 on native targets). A slot costs
memory only once a run has used it. A start with every slot taken throws
nothing: the sub-surface or content program fails at once, its `failure()`
saying that the program already runs as many ManagedThread runs as it can
(with the number), and its end is told as any failure's is; the window lays
out and goes on. The system refusing the range, a slot's memory or the
thread, or a guest module (where no ManagedThread runs), fails it the same
way, its `failure()` naming that cause instead.

## Coming from Windows Forms

| Need | Windows Forms | GUI.Forms |
|---|---|---|
| Stop work that hangs | leave the thread running, or end the process | the stop kills the run after its grace; the run goes at its next safe point |
| Survive a crash in background work | the process ends | the run ends as `crashed`, parked for the process's life |
| Bound how long work runs | a timer and a flag the work checks | `ContentBudget::deadline` |
| See why work was stopped | nothing | `managed_diagnostics()` |

## Where it lives

- `include/stxlib/managed_thread.hpp` in STXlib: the ManagedThread, its
  supervisor and its diagnostics.
- `tools/managed_safepoints` in STXlib: the safe-point plugin; its
  runtime words are `src/core/managed_poll.hpp`, and
  `cmake/StxlibManagedProfile.cmake` holds `stxlib_managed_profile`.
- {src}`include/gui_forms/content/execution/content_execution.hpp`: the
  choice of thread.
- {src}`src/core/surface_root/sub_surface/sub_surface.cpp` and
  {src}`src/core/content/operation/content_worker.cpp`: the two runners.

## See also

- [GUI.Forms sub-surfaces](sub-surfaces.md#when-content-freezes)
- [GUI.Forms content surfaces](content-surfaces.md#when-content-freezes)
- [Built on STXlib](built-on-stxlib.md)
