# Chesterton's fences

Do not take a fence down until you know why it was put up. Each entry here is
a rule that a check holds, so nobody has to remember it. Read an entry when
its check stops you, or before you change the check. The checks are scripts
under `tools/`; [Repository tools](tools.md) has their commands.

## Drawing and windows

### A window is drawn before it is shown

`check_first_frame_show.py` refuses a native call that shows a window unless a
comment beside it says how the first frame got there first. Without the rule,
a busy machine shows people an empty window.

### Drawing never uses the system's trigonometry

`host_trig_check.py` refuses the host's `sin`, `cos`, `tan`, `atan2` and
`hypot` in the engine, the controls and the renderers. Each system rounds the
last bits differently, so the same picture would differ between machines.
STXlib's functions give one answer everywhere.

### Controls read the resolved look

`check_theme_asks.py` refuses a control that asks the theme directly. The
look is resolved once and kept; a control that asks again can get an answer
that differs from what is on the screen.

## Memory and lifetime

### Internal storage uses our allocator

`check_internal_allocations.py` refuses first-party code that reaches the
system's allocator, and `check_membrane_lint.py` warns early from the source
alone. The allocator's guarantees hold only for memory that comes from it.

### A list is not changed while something walks it

`check_iteration_appends.py` refuses a loop over a member list whose body can
reach code that changes that list. When the list grows, the loop goes on
reading memory that has been freed.

### Positions belong to their container

`check_index_arithmetic.py` refuses computed indices and offset pointers
outside the containers. A position the container hands out is known to be
inside it. A sum is only believed to be.

## Calls across a boundary

### Application code runs through one door

`check_call_outs.py` refuses running a program's handler except through the
call-out functions. A handler may close or destroy the window that called it,
and the call-out reports whether the caller is still there.

### The system calls us through one door

`check_native_boundaries.py` refuses a native callback that can let an
exception out. An exception must not travel into the operating system's code;
`call_failing_fast` reports it and ends the process.

### Handles are identities

`check_abi_handles.py` refuses a C handle that is an address. A program can
keep a handle after the object is gone; a stale identity is refused, and a
stale address is written through.

### Every wait can be ended

`check_wait_rules.py` refuses a blocking wait that its owner cannot stop.
A wait without a stop becomes a program that will not close.
