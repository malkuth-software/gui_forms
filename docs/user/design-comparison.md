# Desktop toolkit comparison

This page compares GUI.Forms with STXlib, **Qt Widgets 6**, **GTK 4** with GLib and
**Windows Forms** on .NET, row by row, on what a desktop program depends on: how a form
is stored and loaded, how a resize reaches the screen, who keeps a control alive, how
work returns from a thread, what happens to an exception in a callback, and which
results are the same on every host. Each table cell gives the answer in bold and the
mechanism under it. **Green** marks an answer that serves the row's goal, **red** a cost
or a missing guarantee, and **grey** a mechanism with no verdict. A favorable answer can
be **No**: a child that needs no native window of its own saves a handle.

## Building and changing a form

<div class="gf-comparison" role="region" aria-label="Form design" tabindex="0">
<table>
<thead><tr><th scope="col">Form design</th><th scope="col">GUI.Forms</th><th scope="col">Qt Widgets 6</th><th scope="col">GTK 4</th><th scope="col">Windows Forms</th></tr></thead>
<tbody>
<tr><th scope="row">What does the designer save?</th><td>XML form</td><td>.ui XML</td><td>Builder XML</td><td>Generated code</td></tr>
<tr><th scope="row">Can the toolkit construct the tree directly from that XML at run time?</th><td class="benefit"><b>Yes</b><br>Form loader</td><td class="benefit"><b>Yes</b><br><code>QUiLoader</code></td><td class="benefit"><b>Yes</b><br><code>GtkBuilder</code></td><td class="cost"><b>No</b><br>Designer code</td></tr>
<tr><th scope="row">Can a style sheet select parts of a standard control?</th><td class="benefit"><b>Yes</b><br>Parts</td><td class="benefit"><b>Yes</b><br>Subcontrols</td><td class="benefit"><b>Yes</b><br>CSS nodes</td><td class="cost"><b>No</b><br>Control properties</td></tr>
<tr><th scope="row">What does an application use to find a named control?</th><td>Stable ID</td><td>Object name</td><td>Builder ID</td><td>Name</td></tr>
</tbody></table></div>

A GUI.Forms form declares controls, identities and bindings. A theme
can address the parts of a control without the form naming that theme.
The same control identity is available to the application's code and
to an [agent inspecting a running window](mcp-reading-state.md).
A change to the appearance can therefore leave both the document
and the program that operates it alone.

[Qt Widgets Designer](https://doc.qt.io/qt-6/designer-using-a-ui-file.html) gives a project a choice.
It can compile the description to C++ or load it into a running
program. [Qt style sheets](https://doc.qt.io/qt-6/stylesheet.html) can select subcontrols
such as a combo box arrow. [GtkBuilder](https://docs.gtk.org/gtk4/class.Builder.html) constructs
an object graph from XML. The tree of [GTK CSS nodes](https://docs.gtk.org/gtk4/css-overview.html)
can include several nodes for a single widget.

The [Windows Forms designer](https://learn.microsoft.com/en-us/dotnet/desktop/winforms/controls-design/designer-overview) writes the statements
that create the controls and assign their properties. A program
changes a control's appearance at run time through its properties,
a renderer (`ToolStripRenderer`) or owner draw. The [porting guide](for-windows-forms-developers.md)
maps the corresponding APIs.

## From a resize to the next frame

<div class="gf-comparison" role="region" aria-label="Window and drawing" tabindex="0">
<table>
<thead><tr><th scope="col">Window and drawing</th><th scope="col">GUI.Forms</th><th scope="col">Qt Widgets 6</th><th scope="col">GTK 4</th><th scope="col">Windows Forms</th></tr></thead>
<tbody>
<tr><th scope="row">Does an ordinary child need its own native window?</th><td class="benefit"><b>No</b></td><td class="benefit"><b>No</b></td><td class="benefit"><b>No</b></td><td class="cost"><b>Yes</b><br>HWND</td></tr>
<tr><th scope="row">Who places the children?</th><td>Dock, anchor or layout</td><td><code>QLayout</code></td><td>Layout manager</td><td>Layout engine</td></tr>
<tr><th scope="row">Can paint code supply a retained drawing?</th><td class="benefit"><b>Yes</b><br>Picture</td><td class="cost"><b>No</b><br><code>paintEvent</code></td><td class="benefit"><b>Yes</b><br>Snapshot nodes</td><td class="cost"><b>No</b><br><code>OnPaint</code></td></tr>
<tr><th scope="row">Does requesting a repaint force immediate painting?</th><td class="benefit"><b>No</b><br>Mark dirty</td><td class="benefit"><b>No</b><br><code>update()</code></td><td class="benefit"><b>No</b><br><code>queue_<wbr>draw()</code></td><td class="benefit"><b>No</b><br><code>Invalidate()</code></td></tr>
<tr><th scope="row">Can a handler reenter dispatch by pumping pending events?</th><td class="benefit"><b>No</b></td><td class="cost"><b>Yes</b><br><code>processEvents</code></td><td class="cost"><b>Yes</b><br>Main context</td><td class="cost"><b>Yes</b><br><code>DoEvents</code></td></tr>
</tbody></table></div>

In **GUI.Forms** a resize changes the space the layout distributes, and a
label's changed text changes its measured width; both settle in one layout pass
before the frame is drawn. Code that reads arranged geometry brings the
layout up to date at that point. A control that only moves keeps its
retained picture and is drawn at its moved origin; a change to its lettering
records a fresh picture. The rasterizer draws the exposed parts of both
pictures without calling into either control.

[GTK's drawing model](https://docs.gtk.org/gtk4/drawing-model.html) also separates a widget's
snapshot from rendering: a widget contributes render nodes to a scene that
GTK reuses. In [Qt Widgets](https://doc.qt.io/qt-6/qwidget.html), child widgets share their
window's backing store. Qt combines update requests before it delivers a
paint event, and the backing store keeps pixels, so painting a region again
calls the widget's drawing code. Qt Quick has a separate scene graph.

A [Windows Forms control](https://learn.microsoft.com/en-us/dotnet/api/system.windows.forms.control.handle) has a native window handle once it is created.
A batch of changes can use [SuspendLayout](https://learn.microsoft.com/en-us/dotnet/api/system.windows.forms.control.suspendlayout) and
ResumeLayout to avoid repeated layout. [Invalidate](https://learn.microsoft.com/en-us/dotnet/api/system.windows.forms.control.invalidate)
adds an area to the update region. A custom control reads its state in
[OnPaint](https://learn.microsoft.com/en-us/dotnet/desktop/winforms/controls/custom-painting-drawing) when Windows requests the repaint.
Double buffering hides the intermediate drawing.

The drawing path also decides where a program runs. GUI.Forms carries its
CPU rasterizer and [font collection](factory-bundle.md) with the program,
so a remote desktop draws through the same path as a local one.
[Avalonia on Windows](https://docs.avaloniaui.net/docs/platform-specific-guides/windows)
defaults to Skia over Direct3D through ANGLE and falls back to software
rendering where acceleration is unavailable. Retaining a scene and choosing
a graphics backend are independent decisions.

The event loop decides what a handler can observe. Calling
[DoEvents](https://learn.microsoft.com/en-us/dotnet/api/system.windows.forms.application.doevents), [processEvents](https://doc.qt.io/qt-6/qeventloop.html)
or [iterating a GLib context](https://docs.gtk.org/glib/method.MainContext.iteration.html) from a handler runs other handlers
in the middle of its change. GUI.Forms has no call that pumps pending
events from a handler, so a dispatch finishes before the next begins. A
modal window and a host dialog are the exceptions: each runs a nested loop. [How GUI.Forms works](how-gui-forms-works.md)
shows the seven layers and describes the Windows Forms differences
in detail.

## Controls and events

<div class="gf-comparison" role="region" aria-label="Object lifetime" tabindex="0">
<table>
<thead><tr><th scope="col">Object lifetime</th><th scope="col">GUI.Forms</th><th scope="col">Qt Widgets 6</th><th scope="col">GTK 4</th><th scope="col">Windows Forms</th></tr></thead>
<tbody>
<tr><th scope="row">Who holds an attached child?</th><td>Shared owner</td><td>Parent object</td><td>Container reference</td><td>Control collection</td></tr>
<tr><th scope="row">When reusing an editor, does this reference keep it alive after removal?</th><td class="benefit"><b>Yes</b><br><code>shared_<wbr>ptr</code></td><td class="cost"><b>No</b><br>Raw pointer</td><td class="benefit"><b>Yes</b><br>Strong ref.</td><td class="benefit"><b>Yes</b><br>Managed ref.</td></tr>
<tr><th scope="row">Can an observer detect destruction or collection without owning the object?</th><td class="benefit"><b>Yes</b><br><code>weak_<wbr>ptr</code></td><td class="benefit"><b>Yes</b><br><code>QPointer</code></td><td class="benefit"><b>Yes</b><br><code>GWeakRef</code></td><td class="benefit"><b>Yes</b><br><code>WeakReference</code></td></tr>
<tr><th scope="row">Can a subscription end automatically with its observer?</th><td class="benefit"><b>Yes</b><br>Owner token</td><td class="benefit"><b>Yes</b><br>Receiver</td><td class="benefit"><b>Yes</b><br>Object signal</td><td class="cost"><b>No</b><br>Ordinary event</td></tr>
<tr><th scope="row">Does releasing the last strong reference determine when the object dies?</th><td class="benefit"><b>Yes</b></td><td>Parent or caller</td><td class="benefit"><b>Yes</b></td><td class="cost"><b>No</b><br>Collector</td></tr>
</tbody></table></div>

### Keeping an editor after closing its document

In **GUI.Forms**, detach the editor and keep a strong reference to it.
The [parent](retained-tree.md) held the only other strong reference
while the editor belonged to the document; the editor's reference back
to its parent is weak. `dispose()` ends the editor's active life
separately, whether or not its storage remains. An event connected with
`on` belongs to the observing component, and disposing that component
revokes the connection.

In **Qt Widgets**, a [parent deletes its children][qobject] when it is
deleted. A program that keeps an editor reparents it first. A [`QPointer`][qpointer] lets an observer discover
that an object has been destroyed. It gives the observer no ownership.
A signal connected to a receiver is disconnected when the receiver
is destroyed. Qt advises [deferring deletion][qobject] of an object
that is handling an event.

In **GTK 4**, take a [strong reference][gobject] before removing the
widget from its container. A [`GWeakRef`][gweak] yields a strong
reference while the object lives. On the UI thread,
[`g_signal_connect_object`][gsignal] ties a handler to the lifetime of
another object. An ordinary connection with a pointer
to application data leaves the lifetime of that data to the caller.

In **Windows Forms**, [clearing a control collection][wclear] leaves
the controls undisposed and reusable; the program calls
[`Dispose`][wdispose] when it is done with them. A long-lived publisher
[keeps a subscriber reachable][wevent] through its delegate, so a form
that subscribes to application events unsubscribes explicitly, even
when nothing else refers to the form. A [weak reference][weak] leaves
the object to the collector.

### A command that destroys its sender

A GUI.Forms control completes its change before it raises the event.
When the handler returns, the dispatching code checks whether the
sender survived. A list that survived can have lost the row that
raised the event, so the control reads its current selection again
rather than the one it held before the call.
[State and lifecycle](reliability-state.md) shows both paths through
the callback.

An editor ported from Windows Forms that defers closing a document
to the end of its event handler can close it inside the handler in
GUI.Forms. What becomes
of a save or a preview that outlives the document remains the
program's decision.

## Work on another thread

A background task finishes a preview. The document window is open,
but the user has switched to another file, and the control the
preview was for has been removed, destroyed or reused for that file.

<div class="gf-comparison" role="region" aria-label="Dispatch and threads" tabindex="0">
<table>
<thead><tr><th scope="col">Dispatch and threads</th><th scope="col">GUI.Forms</th><th scope="col">Qt Widgets 6</th><th scope="col">GTK 4</th><th scope="col">Windows Forms</th></tr></thead>
<tbody>
<tr><th scope="row">Where does a worker send a UI update?</th><td>Window or control</td><td>Receiver thread</td><td>Main context</td><td>Control handle</td></tr>
<tr><th scope="row">Does removing a live child alone cancel the named work?</th><td class="benefit"><b>Yes</b><br>Control post</td><td class="cost"><b>No</b><br>Queued signal</td><td class="cost"><b>No</b><br>Context task</td><td>Handle dependent</td></tr>
<tr><th scope="row">Can the caller set a worker stack size?</th><td class="benefit"><b>Yes</b><br>Thread</td><td class="benefit"><b>Yes</b><br><code>QThread</code></td><td class="cost"><b>No</b><br><code>g_<wbr>thread_<wbr>new</code></td><td class="benefit"><b>Yes</b><br>Thread</td></tr>
<tr><th scope="row">Can a mistaken second lock go undiagnosed in a checked build?</th><td class="benefit"><b>No</b><br>Diagnostic</td><td class="cost"><b>Yes</b><br>Blocks</td><td class="cost">Undefined</td><td class="cost"><b>Yes</b><br>Monitor</td></tr>
<tr><th scope="row">Does the wait require a predicate?</th><td class="benefit"><b>Yes</b><br>STXlib</td><td class="cost"><b>No</b><br><code>QWaitCondition</code></td><td class="cost"><b>No</b><br><code>GCond</code></td><td class="cost"><b>No</b><br>Monitor</td></tr>
</tbody></table></div>

In **GUI.Forms**, where work is posted states how long it is useful.
A post through `Control::begin_invoke` is cancelled when the control
is detached or disposed before its turn. Work posted through the
window outlives any one control. A control reused for another file
is still attached, so the posted work compares the document identity
before it installs the preview. See [Posting work](threading.md).

For **Qt**, a queued connection delivers the call in the
[receiver's thread][qobject]. Destruction removes its pending events.
For **GTK**, a worker [returns the result to the main context][gthread]
and finds the widget there through a weak reference. In **Windows
Forms**, [`BeginInvoke`][winvoke] sends the delegate to the thread
that owns the control's handle. No toolkit's thread mechanism knows
which file the user is looking at; the identity check is the
program's in all four.

### A worker’s stack

A native STXlib thread starts with 4 MiB of stack by default.
[Qt][qthread] uses the operating system or runtime default unless
the caller sets a size. [GLib's thread constructor][gnew] has no
stack-size parameter. The [.NET thread constructor][wnew] offers
an explicit maximum. The stack size decides whether a recursive layout
pass moved from the UI thread to a worker still fits.

### What a wake-up means

A worker asks for a job. Another worker takes the last one while the
first is waking, so the first finds the queue empty when it acquires
the lock, although the notification was genuine. A wake-up and a job
becoming available are separate events.

With [`QWaitCondition`][qwait], [`GCond`][gcond] and
[`Monitor.Wait`][wwait], the program tests the queue under the lock
and waits again when it is empty. [STXlib's wait](reliability-threads.md)
takes that test as a required argument and runs it before sleeping,
after waking and before reporting a timeout, so every call site shows
the condition it waits for.

The lock decides what a second acquisition does. A .NET [monitor][wlock] permits a
thread to enter again. A second acquisition of the same [`QMutex`][qlock]
blocks the thread indefinitely. [`GMutex`][glock] leaves the behavior
undefined. STXlib diagnoses this use of `Mutex` in debug and sanitizer
builds. Code that depends on reentry needs `RecursiveMutex`.

## Errors at the application boundary

A thrown exception can leave a command halfway through a change. The
row's goal is that no second command runs on that partial state; what
the event loop does next depends on how control entered the program.

<div class="gf-comparison" role="region" aria-label="Callback failure" tabindex="0">
<table>
<thead><tr><th scope="col">Callback failure</th><th scope="col">GUI.Forms</th><th scope="col">Qt Widgets 6</th><th scope="col">GTK 4</th><th scope="col">Windows Forms</th></tr></thead>
<tbody>
<tr><th scope="row">Can dispatch continue after a UI exception escapes the callback?</th><td class="benefit"><b>No</b><br>Fatal boundary</td><td class="cost">Undefined if it escapes</td><td>C signal API</td><td>By policy<br><code>ThreadException</code></td></tr>
<tr><th scope="row">Where is a failed operation reported?</th><td>Operation result</td><td>Slot handles it</td><td>API specific</td><td>UI policy</td></tr>
</tbody></table></div>

In **GUI.Forms**, validation rejects a write before it applies, and a
posted callback leaves its exception on its operation for the caller to
read. At a boundary with no recovery channel, GUI.Forms records the
failure and stops the process. In **Qt**, an exception escaping a slot
through a signal connection is [undefined behavior][qerrors], so every
slot handles its own.

A **GTK** signal has no C++ exception channel. A failed [GLib
precondition assertion][gerrors] logs a critical diagnostic and returns,
and the caller's behavior from there is undefined. **Windows Forms**
[routes unhandled UI exceptions][werrors] to
[ThreadException](https://learn.microsoft.com/en-us/dotnet/api/system.windows.forms.application.threadexception) or lets them propagate, as the program's `UnhandledExceptionMode` sets.
In an **Electron** [renderer][electron], an exception in a DOM listener
during [dispatchEvent][dom] is reported as uncaught. A try block around
the dispatch call cannot catch it.

A callback can also cross a language boundary. A C function signature
cannot carry a C++ exception, so GUI.Forms translates it at the ABI
boundary and delivers it to a C# caller as a
[NativeException](debugging.md), with the native frames attached when
reflection is enabled.

A failure reaching a handler and a change being reversed are separate
guarantees. In GUI.Forms the [validation contract](reliability-errors.md)
specifies what happens to the proposed value. If the handler has
already written to a file, the application owns that side effect.

## Storage, types and arithmetic

A portable program takes part of its behavior from the toolkit and part
from the language runtime. The division shows when the program crosses
a language boundary or moves to another host.

<div class="gf-comparison" role="region" aria-label="Runtime contracts" tabindex="0">
<table>
<thead><tr><th scope="col">Runtime contracts</th><th scope="col">GUI.Forms</th><th scope="col">Qt Widgets 6</th><th scope="col">GTK 4</th><th scope="col">Windows Forms</th></tr></thead>
<tbody>
<tr><th scope="row">Who reclaims control storage?</th><td>Last owner</td><td>Parent or caller</td><td>Last reference</td><td>Collector</td></tr>
<tr><th scope="row">Can a property type be discovered at run time?</th><td class="benefit"><b>Yes</b><br><code>PropertyType</code></td><td class="benefit"><b>Yes</b><br><code>QMetaProperty</code></td><td class="benefit"><b>Yes</b><br><code>GParamSpec</code></td><td class="benefit"><b>Yes</b><br>Reflection</td></tr>
<tr><th scope="row">Does the type of a conversion result distinguish a lossless widening from a checked narrowing?</th><td class="benefit"><b>Yes</b><br><code>as_<wbr>type</code></td><td class="cost"><b>No</b><br><code>QVariant::<wbr>convert</code></td><td class="cost"><b>No</b><br><code>g_<wbr>value_<wbr>transform</code></td><td>Binding handler</td></tr>
<tr><th scope="row">Does the named sine operation guarantee the same bits across supported hosts?</th><td class="benefit"><b>Yes</b><br>STXlib</td><td class="cost"><b>No</b><br><code>qSin</code></td><td>App chooses</td><td class="cost"><b>No</b><br>Math.Sin</td></tr>
</tbody></table></div>

### What happens to a released block?

A Windows Forms control has a managed lifetime: the [garbage collector][gc]
reclaims an unreachable object, and its native resources keep their own
release rules. GTK counts references to GObjects, and
[GLib's allocator][gmem] uses the system heap. `g_malloc` ends the
process on exhaustion; [`g_try_malloc`][gtry] returns null instead, for
code that recovers. Qt describes
[allocation failure][qerrors] separately for its containers and the
rest of the framework.

GUI.Forms routes its own objects through [STXlib's allocator](reliability-memory.md).
For a small object, the record that makes a block available again
lives outside the block, so the allocator checks a later release
without following a link through bytes the program once owned. The
property holds across the C interface, where a caller releases a handle
through the library.

### Which conversions can fail?

A form designer knows a property's name before it knows the control's
type. [Qt's `QVariant`][qvalue] and
[GTK's `GValue`][gvalue] support conversions between types discovered
at run time. Windows Forms offers a [binding conversion event][wvalue]
for translating an edited value back to its data source.

A property inspector obtains its description from
[`QMetaProperty`][qproperty], [`GParamSpec`][gproperty] or a
[.NET property description][wproperty]. In GUI.Forms a property
describes itself through `type()`.

GUI.Forms uses [`as_type`](properties.md#types-and-conversions-as_type)
in compiled code and in dynamic bindings alike. A statically known,
lossless widening returns the destination type; a data-dependent
conversion returns an optional result, so the type of a C++ expression
shows whether it has a failure to handle. The [STXC rules](reliability-stxc.md) extend that approach
to borrowing, indexing and lifetime. In managed Windows Forms code
the CLR supplies [array bounds][bounds] and [type checks][casts] at run time.

### Will the same angle produce the same coordinate?

Microsoft documents that [`Math.Sin`][wsin] can differ across
architectures and operating systems. For an ordinary floating-point
argument, [Qt's `qSin`][qsin] calls the standard sine function. A GTK
program drawing a plot in C chooses its own math library.

GUI.Forms takes the elementary functions in its drawing code from
STXlib. For a given kernel, input and specified arithmetic environment,
the result is the same to the last bit on every host, so a change of
processor keeps the side of a pixel boundary a point falls on. [Reproducible floating
point](reliability-math.md) explains how the scalar and vector
implementations share that result.

## Ownership in other languages

Inspection reads a value without prolonging its lifetime; destruction
releases resources at a known point. The word *reference* means any of
three things: permission to read, a claim on an object's lifetime, or a
route by which a collector finds it. The tables take a document with
two views: each view reads the document, and the document notifies each
view.

<div class="gf-comparison" role="region" aria-label="Language guarantees" tabindex="0">
<table>
<thead><tr><th scope="col">Language guarantees</th><th scope="col">GUI.Forms C++</th><th scope="col">Rust</th><th scope="col">Swift</th><th scope="col">C# / .NET</th></tr></thead>
<tbody>
<tr><th scope="row">Does inspection through this reference extend the object’s lifetime?</th><td class="benefit"><b>No</b><br><code>BorrowedSpan</code></td><td class="benefit"><b>No</b><br>&amp;T</td><td class="cost"><b>Yes</b><br>Strong ref.</td><td class="cost"><b>Yes</b><br>Live GC root</td></tr>
<tr><th scope="row">While a read-only view is still in use, does the compiler exclude writes to the same data through another ordinary reference?</th><td class="cost"><b>No</b></td><td class="benefit"><b>Yes</b><br>Safe Rust</td><td class="cost"><b>No</b></td><td class="cost"><b>No</b></td></tr>
<tr><th scope="row">Does the last owner determine when the value is destroyed?</th><td class="benefit"><b>Yes</b><br><code>shared_<wbr>ptr</code></td><td class="benefit"><b>Yes</b><br>Box or Rc</td><td class="benefit"><b>Yes</b><br>ARC</td><td class="cost"><b>No</b><br>GC</td></tr>
<tr><th scope="row">Can unreachable strong cycles be reclaimed automatically?</th><td><b>No</b><br><code>shared_<wbr>ptr</code></td><td><b>No</b><br>Rc</td><td><b>No</b><br>ARC</td><td><b>Yes</b><br>GC</td></tr>
</tbody></table></div>

With a [Rust borrow](https://doc.rust-lang.org/book/ch04-02-references-and-borrowing.html), the compiler restricts access
for the duration of the loan; interior mutability has a contract of its
own. In C++ a [const access path](https://eel.is/c++draft/dcl.type.cv)
limits writes through that path only, and the owner keeps a writable
path to the same data. Through a GUI.Forms [borrowed view](reliability-memory.md#what-a-read-only-view-protects)
the owner still changes the collection; a checked view detects the
change on its next access, a plain span does not.

With [Rust Rc](https://doc.rust-lang.org/book/ch15-06-reference-cycles.html), [Swift ARC](https://docs.swift.org/swift-book/documentation/the-swift-programming-language/automaticreferencecounting/)
or C++ shared ownership, a view that owns its document and a document
that owns the view keep each other alive; a weak observer breaks the
cycle. GUI.Forms refuses a cycle when a control is attached, and a
callback that captures its owner forms one all the same. Collecting a
cycle and refusing to build one are separate capabilities. The
[.NET collector][gc] reclaims an isolated cycle, but an event on a
reachable service keeps its subscriber reachable.
[Closing a modeless form](https://learn.microsoft.com/en-us/dotnet/api/system.windows.forms.form.close) disposes it;
a modal dialog shown with `ShowDialog` is disposed explicitly. In
either case a reference to the disposed object stays valid to hold and
invalid to use.

In a tree of controls the program knows when it detaches a view and
ends its subscriptions, and a collector adds nothing to that decision.
A document graph with arbitrary cross-links has groups of nodes with
no single owner, which tracing recovers when the last path from the
program goes. The cycle rows show which strategy each system takes.

## References inside a browser engine

<div class="gf-comparison" role="region" aria-label="After the owner lets go" tabindex="0">
<table>
<thead><tr><th scope="col">After the owner lets go</th><th scope="col">GUI.Forms</th><th scope="col">Blink Oilpan</th><th scope="col">Chromium MiraclePtr</th></tr></thead>
<tbody>
<tr><th scope="row">Does this field participate in keeping its target alive?</th><td><b>Yes</b><br><code>shared_<wbr>ptr</code></td><td><b>Yes</b><br>Traced Member</td><td><b>No</b><br><code>raw_<wbr>ptr</code></td></tr>
<tr><th scope="row">Can unreachable cycles of those fields be collected?</th><td><b>No</b></td><td><b>Yes</b></td><td>Non-owning</td></tr>
<tr><th scope="row">Can storage stay reserved after the object’s C++ lifetime ends?</th><td><b>Yes</b><br>Combined block with weak refs</td><td>Collector decides</td><td><b>Yes</b><br><code>BackupRefPtr</code></td></tr>
</tbody></table></div>

[Blink’s Oilpan](https://chromium.googlesource.com/chromium/src/+/main/third_party/blink/renderer/platform/heap/BlinkGCAPIReference.md) follows traced edges from roots.
A Persistent handle roots an object from outside the managed heap, a
live object traces its Member fields, and a WeakMember lets its target
go. A document and views reachable only from one another do not keep
the group alive.

[Chromium’s raw_ptr](https://chromium.googlesource.com/chromium/src/+/main/base/memory/raw_ptr.md) serves another purpose.
With BackupRefPtr on a supported allocation, a free runs the destructor
and holds the storage back from reuse while outstanding pointers
remain; dereferencing such a pointer is still invalid. A GUI.Forms
weak owner acquires a strong reference before every use instead, and a
generation stamp detects a change to a *living* collection.

## Native allocators

The rows test two properties of repeatable allocation: the program
fixes the policy it ships, and a write within a freed payload leaves
the free list intact.

<div class="gf-comparison" role="region" aria-label="Small allocations" tabindex="0">
<table>
<thead><tr><th scope="col">Small allocations</th><th scope="col">stx_minmallocpp</th><th scope="col">glibc malloc</th><th scope="col">mimalloc</th><th scope="col">jemalloc</th></tr></thead>
<tbody>
<tr><th scope="row">Can a write within a freed block corrupt free-list links?</th><td class="benefit"><b>No</b><br>Bitmaps</td><td class="cost"><b>Yes</b><br>tcache</td><td class="cost"><b>Yes</b><br>Encoded in secure modes</td><td>Cache of pointers</td></tr>
<tr><th scope="row">Can the environment override the program’s allocator policy?</th><td class="benefit"><b>No</b></td><td class="cost"><b>Yes</b><br>Tunables</td><td class="cost"><b>Yes</b><br>Options</td><td class="cost"><b>Yes</b><br><code>MALLOC_<wbr>CONF</code></td></tr>
</tbody></table></div>

[glibc](https://sourceware.org/glibc/manual/latest/html_node/Memory-Allocation-Tunables.html)
uses a [key and a confirming search](https://sourceware.org/pipermail/libc-alpha/2021-July/128617.html)
to recognize repeated releases in its thread cache.
[mimalloc](https://github.com/microsoft/mimalloc) can encode links,
guard pages and check padding. [jemalloc](https://jemalloc.net/jemalloc.3.html)
offers build-time debugging and runtime configuration. In STXlib a
write confined to the old payload cannot change the allocator's next
choice of block. The [page protocol](reliability-memory.md) explains
why this remains true when a different thread releases the block.

[qobject]: https://doc.qt.io/qt-6/qobject.html
[qpointer]: https://doc.qt.io/qt-6/qpointer.html
[qthread]: https://doc.qt.io/qt-6/qthread.html
[qwait]: https://doc.qt.io/qt-6/qwaitcondition.html
[qlock]: https://doc.qt.io/qt-6/qmutex.html
[qerrors]: https://doc.qt.io/qt-6/exceptionsafety.html
[qvalue]: https://doc.qt.io/qt-6/qvariant.html
[qsin]: https://codebrowser.dev/qt6/qtbase/src/corelib/kernel/qmath.h.html
[gobject]: https://docs.gtk.org/gobject/concepts.html
[gweak]: https://docs.gtk.org/gobject/struct.WeakRef.html
[gsignal]: https://docs.gtk.org/gobject/func.signal_connect_object.html
[gthread]: https://docs.gtk.org/gtk4/section-threading.html
[gcond]: https://docs.gtk.org/glib/method.Cond.wait.html
[glock]: https://docs.gtk.org/glib/method.Mutex.lock.html
[gerrors]: https://docs.gtk.org/glib/warnings.html
[gmem]: https://docs.gtk.org/glib/memory.html
[gtry]: https://docs.gtk.org/glib/func.try_malloc.html
[gvalue]: https://docs.gtk.org/gobject/method.Value.transform.html
[wclear]: https://learn.microsoft.com/en-us/dotnet/api/system.windows.forms.control.controlcollection.clear?view=windowsdesktop-9.0
[wdispose]: https://learn.microsoft.com/en-us/dotnet/api/system.windows.forms.control.dispose
[wevent]: https://learn.microsoft.com/en-us/dotnet/csharp/programming-guide/events/how-to-subscribe-to-and-unsubscribe-from-events
[winvoke]: https://learn.microsoft.com/en-us/dotnet/api/system.windows.forms.control.begininvoke?view=windowsdesktop-9.0
[wwait]: https://learn.microsoft.com/en-us/dotnet/api/system.threading.monitor.wait
[wlock]: https://learn.microsoft.com/en-us/dotnet/api/system.threading.monitor.enter
[werrors]: https://learn.microsoft.com/en-us/dotnet/api/system.windows.forms.unhandledexceptionmode?view=windowsdesktop-9.0
[gc]: https://learn.microsoft.com/en-us/dotnet/standard/garbage-collection/fundamentals
[wvalue]: https://learn.microsoft.com/en-us/dotnet/api/system.windows.forms.binding.parse
[wsin]: https://learn.microsoft.com/en-us/dotnet/api/system.math.sin
[electron]: https://www.electronjs.org/docs/latest/tutorial/process-model
[dom]: https://developer.mozilla.org/en-US/docs/Web/API/EventTarget/dispatchEvent

[gnew]: https://docs.gtk.org/glib/ctor.Thread.new.html
[wnew]: https://learn.microsoft.com/en-us/dotnet/api/system.threading.thread.-ctor
[qproperty]: https://doc.qt.io/qt-6/qmetaproperty.html
[gproperty]: https://docs.gtk.org/gobject/class.ParamSpec.html
[wproperty]: https://learn.microsoft.com/en-us/dotnet/api/system.reflection.propertyinfo.propertytype?view=net-10.0

[bounds]: https://learn.microsoft.com/en-us/dotnet/api/system.indexoutofrangeexception
[casts]: https://learn.microsoft.com/en-us/dotnet/api/system.invalidcastexception
[weak]: https://learn.microsoft.com/en-us/dotnet/api/system.weakreference
