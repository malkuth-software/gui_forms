(why-gui-forms)=
# Why GUI.Forms

GUI.Forms is an MIT-licensed C++20 toolkit for macOS, Windows and Linux in
which the control tree stays open to change for as long as the program
runs. A program builds its interface from a form document, in C++, or both;
a control created five minutes after launch has the same place in the tree,
the same property system and the same means of inspection as one the form
declared. The design takes the run-time tree from Rocklyte Systems' Athena
DML and Pandora engine, and from Windows Forms the shape of a program that
creates a button, names it, docks it and handles its click in a few lines.

The differences below are the reasons to choose it; the
[desktop toolkit comparison](design-comparison.md) sets them against Qt
Widgets, GTK and Windows Forms in detail.

## A program that describes itself

A screenshot shows that a Save button is dim. Only the running program can
say which Save button it is, whether it is enabled, which command it
invokes and what the selection is. A GUI.Forms program answers those
questions over [MCP](mcp-reading-state.md) from its control tree, and an
agent operates it through the same tree. The stable ID that names a control
in its form names it in a binding, a test and a running window; a
translated label or a change of theme leaves the ID unchanged. Windows Forms
exposes `Name` to UI Automation as `AutomationId`, but nothing in it serves
the tree to a client by itself.

## A look the application owns

A [theme](design-language.md) can change the construction of a control down
to its individual parts, while the application keeps its commands, values
and keyboard behavior. Windows Forms draws stock controls through the
system's visual styles or the control's `OnPaint`; a GUI.Forms theme is data
the program loads.

GUI.Forms carries its own text engine, [fonts](factory-bundle.md),
arithmetic and CPU rasterizer. With the same inputs, scale and rendering
settings, a layout made on the developer's machine is the layout on the
customer's: text measurement reads no installed font.

## Cost in proportion to change

A meter that updates sixty times a second costs the meter, not the thousand
controls around it. GUI.Forms keeps each control's drawing, composes the
changed regions, and lets a live surface publish frames at its own rate
while the rest of the window stays at rest.
[How GUI.Forms works](how-gui-forms-works.md) follows one change to the
screen.

## Defined behavior when the tree changes under a callback

A callback can close the document that raised it, a worker can finish after
its destination is gone, and a form can supply a value outside a property's
range. GUI.Forms defines what the tree, the GUI.Forms dispatcher and the
property system do in each case;
[Reliability by design](reliability.md) lists the cases and what decides
each.

## See also

- [About GUI.Forms](about-gui-forms.md): capabilities, bindings, dependencies
  and licensing.
- [Build your first window](first-window.md): a working program.
