# Design decisions

Each rule below was set by an architecture decision record. A record states
the context, the decision, its consequences and the options that lost; the
records are kept in the
[`decisions/`](https://github.com/malkuth-software/notes/tree/gui_forms/decisions)
directory of the project's notes repository, on its `gui_forms` branch. The
user page that owns each rule describes it in full.

| Rule | Where it is described | Record |
|---|---|---|
| Compatibility stops at the Windows Forms-shaped API. A control that depends on native handles or messages is ported to GUI.Forms drawing and input; there is no general `HWND` or message emulation, and `WndProc` overrides and raw message dispatch are outside the compatibility rule. | [For Windows Forms developers](../user/for-windows-forms-developers) | [ADR-001](https://github.com/malkuth-software/notes/blob/gui_forms/decisions/ADR-001-portable-compatibility-controls.md) |
| The Windows Forms API GUI.Forms covers is defined by a captured catalog of what programs call, and its behavior by GUI.Forms' own traces. Loading an unchanged Windows Forms binary is a best-effort experiment, not a requirement. | [For Windows Forms developers](../user/for-windows-forms-developers) | [ADR-002](https://github.com/malkuth-software/notes/blob/gui_forms/decisions/ADR-002-captured-facade-before-unchanged-binary.md) |
| GUI.Forms publishes and tests one event order, and a form document's assignments run in the order they are written. | [Order of events in a window](../user/order-of-events-in-a-window) | [ADR-003](https://github.com/malkuth-software/notes/blob/gui_forms/decisions/ADR-003-observable-ordering.md) |
| One text engine draws text, with identical output on every platform; no host text renderer draws interface text. | [Text engine](../user/text-engine) | [ADR-004](https://github.com/malkuth-software/notes/blob/gui_forms/decisions/ADR-004-one-text-rasterization-engine.md) |
| GUI.Forms publishes a machine-readable consumption manifest for each named snapshot a consumer builds against, and does not freeze an interface because one consumer calls it. | [Evidence index](evidence) | [ADR-006](https://github.com/malkuth-software/notes/blob/gui_forms/decisions/ADR-006-independent-predecessors-and-negotiated-consumption.md) |
| A retained control, a window session, a native host identity and a compatibility handle lease are four identities with separate state machines; a retained identity is never returned as a native handle. | [Lifecycle](../user/lifecycle) | [ADR-014](https://github.com/malkuth-software/notes/blob/gui_forms/decisions/ADR-014-lifecycle-contract.md) |
| Shaped text belongs to its content: it is prepared ahead of painting, keyed by what affects it, and owned by the control or its window, so recording a picture again never shapes unchanged text again. | [Text engine](../user/text-engine) | [ADR-015](https://github.com/malkuth-software/notes/blob/gui_forms/decisions/ADR-015-text-prepared-and-owned-by-content.md) |
| Animation runs on control-owned motion values and the window's motion clock, or on UI timers the control stops when it settles; each control damages only what it changes. | [Animation and live content](../user/animation-and-live-content) | [ADR-016](https://github.com/malkuth-software/notes/blob/gui_forms/decisions/ADR-016-retire-active-surfaces.md) |
