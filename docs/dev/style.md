# Style guide

GUI.Forms sources follow one house style: an orthodox, explicitly spelled
subset of C++20 in which types, ownership, mutation and execution order are
visible at the point of use. The canonical text of the complete style is
[`HOUSE_STYLE.md`](https://github.com/malkuth-software/notes/blob/main/HOUSE_STYLE.md)
on the `main` branch of the project's notes repository. Its sections are
ordered by importance, most important first. Read it in full before writing
or changing code.

Part of the style is checked mechanically by the `house-style` CI job; the
commands are in [Contributing](contributing.md#code-style) and each checker
is described in [Repository tools](tools.md). Everything else, including
ownership, lifetimes, failure states and kernel structure, is checked in
review.

## Retained layout

A control computes its layout when the layout's inputs change and keeps it;
paint, hover, tooltips and pointer input read the kept layout and never flow
content again. A control that invalidates its own layout from `measure`,
`arrange`, `on_layout` or `on_paint` lays out on every call, which is how an
application hangs on a retained toolkit. [Layout](../user/layout.md#retained-layout)
has the rules and what the window does when a control breaks them.
