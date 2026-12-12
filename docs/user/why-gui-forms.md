(why-gui-forms)=
# Why GUI.Forms

How much of a desktop application should you be able to change while
it is running?

In GUI.Forms you can open a document, rearrange the tools around it,
change the type and spacing of every control, and inspect the result
with an agent while the document is still open. The application can
build that interface from a form, construct it in C++ or do both.
A control created five minutes after launch has the same place in
the tree, the same property system and the same means of inspection
as one you put in the original form.

That freedom was the appeal of Rocklyte Systems’ Athena DML and
Pandora engine. Windows Forms supplied another part of the design.
A program should be able to create a button, give it a name, dock it
and handle a click in a few lines. GUI.Forms brings those ideas to
an MIT-licensed C++20 toolkit for macOS, Windows and Linux.

## Let the program describe itself

A screenshot can tell you that the Save button is dim. It takes a
running program to tell you which Save button it is, whether it is
enabled, which command it invokes and what the current selection is.
An agent connected through [MCP](mcp-reading-state.md) can ask those
questions of the control tree and operate the application through it.

A developer can use the same names in the form, a binding, a test and
a conversation about a running window. A translated label or a change
of theme leaves those names intact. For a team building with agents,
that continuity matters as much as the first generated form.

## Give the application a visual identity it can keep

A music player, a spreadsheet and a laboratory instrument have good
reasons to look different. A [theme](design-language.md) can change
the construction of a control down to its individual parts. The
application keeps its commands, values and keyboard behavior.

GUI.Forms supplies the text engine, [fonts](factory-bundle.md),
arithmetic and CPU rasterizer. With the same inputs, scale and
rendering settings, a layout decision made on the developer's machine
can be reproduced on the customer's. A change to the width of a word
need not begin with an inventory of installed fonts.

## Keep a large interface responsive

A meter moving sixty times a second should have little to do with
the cost of the thousand controls around it. GUI.Forms keeps the
drawing of each control and composes the changed regions. A live
surface can publish frames at its own rate. The rest of the window
can remain at rest. [How GUI.Forms works](how-gui-forms-works.md)
follows a change all the way to the screen.

## Choose the behavior you depend on

A callback can close the document that raised it. A worker can finish
after its destination has gone away. A form can supply a value outside
the range of a property. These are everyday consequences of building
an application that can change at run time. GUI.Forms defines how
the tree, dispatcher and property system handle each case.
[Reliability by design](reliability.md) explains which decisions the
toolkit can make for the application.

If you are choosing between GUI.Forms, Qt Widgets, GTK and Windows
Forms, compare [how each toolkit handles the same work](design-comparison.md).
[About GUI.Forms](about-gui-forms.md) covers capabilities, bindings,
dependencies and licensing. [Create your first window](first-window.md)
starts with a working program.
