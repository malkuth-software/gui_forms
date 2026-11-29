# Strict forms: literal JSF AV 206 (design)

JSF AV 206 says that no allocation or deallocation happens after
initialisation. GUI.Forms 1.0.7 does not meet it literally; it bounds memory
instead. This page designs the literal form for the Pi phase, beside the
bounded-memory application. Nothing on this page is code in 1.0.7 (owner,
2026-11-28, STXC ledger B3 F3).

## What 1.0.7 has

- **One fixed block.** A high-integrity build can serve every allocation
  from one block sized at build time
  (`GUI_FORMS_HIGH_INTEGRITY_MEMORY` in `cmake/HighIntegrity.cmake`, over
  STXlib's fixed-region backend). The block lives in static storage, in
  `main`'s frame, or in one host reservation made at start-up. The
  allocator refuses once the block is full. The object-surface gate
  checks that nothing maps memory after start-up.
- **Bounded time.** STXlib's allocator files free runs in a TLSF index,
  so each allocation and release takes a fixed number of steps.
- **The measurement.** A build with `GUI_FORMS_ALLOCATION_SITES=ON` records
  the call site of every library allocation made after
  `initialization_finished()`, and the peak of live library bytes
  (`allocation_sites.hpp`). The site list is the work list below. The
  peak sizes the block.
- **Running out.** When the interface's own structures cannot get memory,
  `fail_fast` reports and stops the program. A content allocation fails
  with a named failure.

## What literal AV 206 needs

An allocation after `initialization_finished()` stops the program. A
strict build turns the measurement into the gate: the first post-start-up
call site reaches `fail_fast` with its stack trace. For a real interface
to run under that rule, these four things change.

1. **Predefined layouts.** A strict form declares every control it will
   ever show. Controls a form shows only sometimes are made at start-up and
   hidden, not made on demand. Collections that grow (list rows, tree
   nodes, tabs) declare a maximum, and their slots are made at start-up.
   Layout already runs on change, never per event, so it allocates only
   when the set of controls changes. Under strict forms that set does not
   change.
2. **Fixed members from the form generator.** Today `form_generator`
   emits `gui_forms::make_control<T>(...)` for each control and keeps a
   shared pointer to it. In strict mode it emits the controls as members of
   the generated form class, built in place with the form, so their
   storage is the form's own. The form itself is made once at start-up.
   The parent-child links stay as they are; only the storage moves.
3. **Text in reserved capacity.** Text controls and models reserve their
   capacity at start-up from a declared maximum, and editing works within
   it: an edit that would exceed it is refused and reported, never grown.
   Prepared text (shaping, line breaks) uses buffers sized for that
   maximum.
4. **Reused display lists.** Each surface keeps its display lists and
   reuses them from frame to frame: a repaint clears and refills, it does
   not reallocate. Their capacity comes from the measured peak, plus a
   declared margin.

## The order of work

1. Run the measurement over the Gallery and Pocket Reference, and file
   each post-start-up site under one of the four headings above, or as a
   bug where an allocation is not needed at all.
2. Add the strict switch to `form_generator` (fixed members), and the
   declared maxima to the growing collections.
3. Add reserved capacity to the text paths and display-list reuse to the
   surfaces.
4. Turn the measurement into the gate in strict builds, and run the
   bounded-memory application on the Pi with it on.

The cost of strict forms belongs to the strict build alone. A normal
build keeps `make_control` and growing containers.
