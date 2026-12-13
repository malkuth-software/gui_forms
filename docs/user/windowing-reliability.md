# Reliability in a windowing toolkit

A field that shows one value while the program acts on another is a
defect that no test of either half finds alone. The text on screen, the
position of a slider and the value the program reads must describe the
same thing at every moment the user can act.

GUI.Forms applies programming standards developed for avionics, where
that agreement is the first requirement of a display. A desktop toolkit
adds a difficulty flight software rarely has: the interface itself
changes while someone is using it.

An application can build a panel from a document,
replace part of it while the program runs, or let an agent inspect
and operate it. Even the code that responds to a change can remove
the control that sent the notification.

GUI.Forms preserves that freedom by limiting the states its own code
can express. **When several parts of the interface must agree, store
the value once. When two states exclude each other, make it impossible
to represent both at once.**

This principle extends from the properties an application sees to the
dialect of C++ in which the toolkit is written and the library that
manages its memory, threads and arithmetic.

## One value, many uses

A text box already has an editing engine that owns its text. Keeping
another string on the control would introduce a second version of
the document. A keystroke, an undo operation, a change through a
binding and an assignment in application code would all have to keep
the two versions in agreement.

In GUI.Forms the text property is a view of the editing engine. An
ordinary label owns its text in a property cell. The application uses
the same expression in either case.

```cpp
(*name_box).text = "Ada";
(*name_label).text = "Ada";
```

A [property](properties.md) belongs to the object that can maintain
its meaning. The application, the form loader and a binding can reach
it in different ways. Each uses the owner's operation to change it.

The [retained tree](retained-tree.md) applies the same idea to space.
Layout determines where a control is. Painting and pointer input use
the geometry the control kept. A button drawn in one place and
sensitive in another would be the spatial equivalent of the dial
with two readings.

## A language for describing valid states

GUI.Forms and its supporting libraries use **Standard Technical
eXtended C++ (STXC)**. This dialect of C++20 combines library types,
rules for writing C++ and tools that enforce those rules across a
project. Its [sources](reliability-stxc-standards.md) include the
Joint Strike Fighter air vehicle C++ standards, AUTOSAR, MISRA and
SEI CERT. Its own [rules](reliability-stxc.md) address the lifetimes
and interactions of objects in a dynamic program.

Consider the result of opening a file. If a record holds a success
flag, a file and an error, it can describe a success with no file
or a failure with a file still open. Every caller has to know which
fields to trust.

STXlib's `OperationResult<T>` holds either a value or an error. Named
factories construct each alternative in the same storage. Producing the
value settles the question of success. No second field can contradict
it.

Sometimes even the possibility of failure can be removed. A program
can request the value of a property in another type.

```cpp
const std::string caption = (*button).visible.as_type(gui_forms::types::string);
```

Every Boolean has a string representation. The compiler selects the
conversion and the caller receives a string. A conversion that can
fail is unavailable in this form. A property editor that discovers
the target type at run time uses the other form of `as_type`. Its
result can be empty, which leaves an empty string free to mean exactly
what the user typed.

## How a change becomes visible

Some relationships depend on the running application. The type
`double` alone cannot express *between this slider's current minimum
and maximum*. The slider can.

Suppose it reads 80 on a scale of 0 to 100. The program changes the
scale to run from 0 to 60.

```cpp
(*slider).set_range(0.0, 60.0);
```

By the time the first range notification reaches the application,
the reading is already 60. If a binding refuses the proposed value,
it has its opportunity to do so while the old reading and both old
limits are still in place. The application never receives a range
notification with a maximum of 60 and a reading of 80.

Track bars, scroll bars and progress bars inherit this behavior from
[RangeControl](../api/generated/gui_forms.RangeControl.rst). The relationship
also has a form a tool can read. The property description places the
value between the properties named `minimum` and `maximum`. A test
can discover those limits and exercise the control at either end.

This is one reason a control can be both inexpensive to use and
difficult to misuse. The owner establishes the relationship when the
range changes. The code that draws the scale, positions the thumb or
reports the value to accessibility software can use the result.

## An event can outlive its sender

An application should be able to close a document from its own Close
button. In C++ that perfectly ordinary action can destroy the object
whose member function is still on the stack.

GUI.Forms treats every call into application code as a point at which
ownership may change. Events, overridable control methods, layout,
painting and C callbacks share a [callback mechanism](reliability-state.md).
When the caller needs to continue afterwards, it can observe its own
lifetime through a small record that survives independently. It can
learn that it was destroyed without reading any of its former storage.

There is a useful simpler case. When the call is the last thing the
sender does, the sender can dispense with the lifetime record for
that call. The source distinguishes these two forms. The build examines
what follows a final call as well as how the call was made.

A control that survives may still have left its parent. A list that
survives may have lost its selected row. Code that needs the current
selection reads it again. Keeping an object alive and keeping its
contents unchanged are separate promises.

## The library beneath the controls

The controls rely on the [common runtime](reliability.md#the-stxlib-membrane)
for the behavior of their storage, threads and calculations.

### Memory that describes itself separately

STXlib retains the thread heaps and size classes of mimalloc's design.
Its [allocator](reliability-memory.md) records the availability of a
block in two bits outside the page. The allocator can find free space
a word at a time. It can establish whether an address begins a live
block without reading through the address.

That arrangement also eliminates a familiar source of corruption.
A stray write to a released object can still damage application data.
It cannot change a link in a free list inside that object. There is
no such link.

### Work with a definite lifetime

Each root has a thread on which its controls change. Work reaches it
through a [dispatcher](threading.md). Below the dispatcher, STXlib
sets the stack policy, supplies locks and waits, and manages the
lifetime of work in a [parallel batch](reliability-threads.md).

The same attention to ownership makes a busy interface predictable
when another program stops responding. The [I/O loop](bounded-io.md)
reserves the storage for a stream in advance. An agent that stops
reading can fill those buffers. At that point the producer can defer
the next message. The reader's delay need never become a growing
allocation in the application.

### A drawing that travels with the application

GUI.Forms shapes and draws its own [text](text-engine.md) and
supplies the [arithmetic](reliability-math.md) behind rotations,
plots, curves and gradients. An application can take its fonts,
layout rules and numerical behavior with it from one desktop to
another. The native host supplies the window, input and accessibility
services.

## When an operation cannot continue

A file may be unavailable. A user can cancel a dialog. An application
can reject a proposed edit. These outcomes belong to the operations
that produce them. Each needs a way to tell its caller what happened
and what it still owns.

Consider instead a handler that throws after other observers have
acted on a change. Simply restoring the old value would leave those
observers acting on a history the control now denies. Where there
is no defined recovery, GUI.Forms records the defect and stops the
process. A logical stack preserves the context of the failure through
exception unwinding. [Error handling](reliability-errors.md) describes
the recovery available to each kind of caller.

## From a desktop application to a dedicated instrument

The property system, ownership rules, callback discipline and common
runtime are part of the ordinary toolkit. A deployment can go further
by deciding which services its program is allowed to acquire.

A desktop application may welcome a theme chosen through its launch
environment. An instrument panel may need the same presentation
regardless of how it was launched. In a
[high-integrity build](reliability-evidence.md) the automatic theme
request is absent from the program. A separate
[memory policy](../dev/strict_forms.md) can give the application a
fixed region in which to allocate.

The last question belongs to the people responsible for the instrument.
How can they establish that the program they ship has the properties
they depend on? [Why trust GUI.Forms?](why-trust-gui-forms.md) follows
that question from the design of a control to the delivered binary.
