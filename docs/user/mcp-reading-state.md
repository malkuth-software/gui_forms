# Read a program's state over MCP

A GUI.Forms program answers MCP calls in plain text built for a model to read: an
outline of the control tree, a reply to each act that says what changed, sections of
internal state, and captures drawn afresh. This page gives the shape of each reply. The
tools and their arguments are listed in [GUI.Forms MCP tools](mcp-tools.md); how a client
connects is in [Talk to a running program](talk-to-a-program.md). Where a UI Automation
client re-reads the tree after `InvokePattern.Invoke` to learn what happened, the reply to
a GUI.Forms act carries that answer.

## Windows and identities

`windows` lists one line per program window, then who holds control:

```text
window "Untitled - Plan Paint" [main] 1024x768 (waiting on a modal window)
dialog (modal window) "Resize" [editor-dialog-1] active 360x220
control: the user has it; your first act asks them
```

- A window's ID is the stable ID the program gave it, else `window.<n>`. Tooltip and
  passive popup windows are never listed. The `window` argument of every tool takes an
  ID or a title; without it a tool reads the active program window, else the newest
  modal window, else the first.
- A node is named by its **stable ID** (`[toolbar.save]`), the ID the program gave the
  control or virtual child; it is also the UI Automation AutomationId. A node without one
  is named by its **runtime ID** (`[#r412]`), valid for this run only.
- An ID that names more than one node is refused as `ambiguous`; `within` names an
  ancestor's stable ID to pick one. An unknown ID is refused as `not_found`, with the
  closest IDs by name in the hint.

## The outline

`snapshot` gives the window line, then one line per node, indented two spaces per level:

```text
window "Untitled - Plan Paint" [main] active 1024x768
  toolbar "Tools" [tools]
    button "Save" [tools.save] focusable actions=press
    button "Open..." [tools.open] focusable actions=press press=opens_dialog
  list "Layers" [layers] focusable multiselectable rows=1..12/240 (228 more rows not shown: act on a row by its ID, as [layers.1] is named, even when it is not shown)
  slider "Zoom" [zoom] focusable value=100 range=10..800 actions=increment,decrement,set_value
```

A line is `role "name" [ID]`, then:

| Part | Meaning |
|---|---|
| `disabled`, `hidden` | Not enabled, not visible (enabled and visible are not named) |
| `focused`, `selected`, `checked`, `mixed`, `read_only`, `expanded`, `busy`, `protected`, `invalid`, `checkable`, `multiselectable`, `focusable`, `modal` | Semantic states; `focused` is never shown on a password field |
| `default`, `cancel` | The button Enter presses, the button Escape presses |
| `hovered`, `pressed` | The pointer's visual state |
| `value=`, `range=a..b` | The value (a number, or quoted text cut at 200 bytes; `text` reads all of it) and the range |
| `bounds=x,y,wxh` | With `bounds` true: logical pixels in window coordinates, the space `pointer` uses |
| `actions=` | The actions it takes besides focus |
| `press=opens_dialog`, `press=opens_popup` | What its press opens; a dialog it opens is read with `dialogs` and answered with `dialog_answer` |
| `rows=first..last/total` | A virtualized list shows a window of its rows; a row it does not show is still reached by its ID |

What the window shows in its popup windows is part of its tree: an open menu, each of its
submenus, a drop-down or a picker follows the window's own nodes, its bounds in the
window's coordinates, and `act`, `pointer` and `keyboard` reach its rows by ID. The nodes
behind an open menu stay listed; an act on one is refused until the menu closes, except
`collapse` on the control that opened it. A tooltip is never in the tree.

Roles are the semantic roles (`button`, `text_box`, `list_item`, `menu_item`, `tree_item`,
`dialog` ...); `find` with an unknown role answers with the whole list. At most 400 nodes
are shown by default (`limit`, up to 5000); a last line counts what was left out, and
another counts the nodes without a stable ID. `find` prints matching lines with the parent
each sits in (`in [tools]`). `text` gives a text control's value, its selection (UTF-8
byte offsets) and up to 200 lines with their byte ranges; for any other node it gives the
full name, value and description.

## The reply to an act

`act`, `pointer`, `keyboard`, `text` with `select`, every `command_<id>` tool and every
program tool that settles post their work to the window, wait until it is idle (no posted
callback, no frame wanted, no timer due within 50 ms) or 5 seconds pass, and reply:

```text
ok: press [tools.bold] (semantic action)
changed: [tools.bold] +checked; [status] value "Ready" -> "Bold"
focus: [canvas] -> [tools.bold]
frames: 2 presented; idle after 34 ms
```

| Line | Meaning |
|---|---|
| `ok: <what>` | What ran, and how (`semantic action`, `pointer`, a command) |
| `changed:` | Nodes whose states, name or value changed (at most 40, then `... and N more`) |
| `added:`, `removed:` | Subtrees that appeared or went, with their node counts |
| `obscured:`, `revealed:` | A modal began or stopped scoping the tree; the nodes behind it were hidden, not removed |
| `focus: a -> b` | Focus moved (a move into or out of a password field is left out) |
| `opened: window "..." [id]`, `closed: window [id]` | Program windows that opened or closed |
| `a dialog opened: [id] ...` | A dialog the act opened, and what to do with it |
| `question: ...` | A question the program raised during the call, how it was answered, and that the user did not see it |
| `effect: ...` | A change the program reports that no node shows; `effect: none (...)` when nothing changed |
| `frames: N presented; idle after M ms` | Or `still busy after M ms: <why>` at the limit |
| `note: ...` | Control went back to the user between this call and the last |
| `pending: ... (how to settle)` | State the program holds outside its document, such as a floating shape |

`terse` true gives counts instead of lists. Typing into a password field replies only
`ok`. A program tool or command that has replied returns once its window settles or
100 ms pass, with `replied after M ms`.

## Wait

`wait` returns `ok: waited M ms` with what it saw, or fails as `timeout` with what was
still busy. `until` is `frame` (the next presented frame; with nothing wanting one, it
returns at once), `idle` (the default), `ms`, `node` (a `target` with `state`, `value` or
`exists`; `-focused` asks for a state the node lacks) or `user_step` (a step a
`needs_user` reply named). A wait lasts at most 5 seconds by default (`timeout_ms`, up to 60 000 ms).

## Inspect

`inspect` returns `== <section>` headed blocks, each cut at 64 KiB. With a `target` the
default is `state`, `layout`, `schema`; without one, `metrics`, `dispatcher`,
`interaction`.

| Section | What it shows |
|---|---|
| `state` | The control's visual state: visible, enabled, hovered, pressed |
| `layout` | The control's requested, arranged and clipped bounds |
| `layout_reasons` | Why the control has its place and size, with overflow records |
| `geometry` | A container's registered geometry: each well, seam, fold, shelf and relief, and where its last layout placed it |
| `paint` | The control's recorded paint operations |
| `alignment` | The window's layout audit: misaligned edges, mismatched gaps, doubled insets and doubled lines, each naming the two controls and the owner that sets the value ([Layout](layout.md#alignment-audit)) |
| `schema` | The node's role and fallback role, its actions (destructive ones marked), description and tooltip |
| `summary` | The window in one paragraph |
| `metrics` | The window's counters, as JSON |
| `dispatcher` | Posted work: pending, posted, invoked, canceled, faulted |
| `interaction` | Pointer, buttons, held keys, hover, press and capture |
| `session` | The host session's counters, as JSON |
| `events` | The last 128 routed pointer and key events and where each went |
| `resources` | The window's images and the counted allocations by subsystem |
| `clipboard` | The clipboard's text, when the program allows a model to read it |
| `contracts` | Every node of the window that breaks its role's contract ([accessibility](accessibility.md#checks-any-window-runs)), one line each |
| `guidelines` | The window's undersized targets, unnamed actions and low-contrast text, one line each |
| `versions`, `frame`, `parts` | Diagnostics ([GUI.Forms AI mode](ai-mode.md#appearance-review-and-diagnostics)) |

A program adds sections of its own ([Add a program's own MCP tools](mcp-program-tools.md)).

## Capture

`capture` draws the window, or a control with `margin` logical units around it (0 to 64),
afresh from the current state: it does not read the screen, so a covered window captures
the same. The reply is a PNG image item and a line giving its size and
scale.

- A window capture composites the window's open popup windows (menus, drop-downs) and its
  tooltip over it unless `popups` is false; overlays inside the window are drawn unless
  `include_overlays` is false.
- Password fields are painted over in gray.
- The in-use sign (the band, AI mode's stripes) is left out unless `include_sign` is
  true.
- `scale` sets device pixels per logical unit (above 0, at most 8); a capture larger than
  16 Mi pixels is refused.
- `points` (1 to 1024, `{x, y}` or `[x, y]` in logical units) answers `x,y #RRGGBB` for
  each, with `alpha` when it is not opaque, or `outside`, instead of an image.

## Batch and scripts

`batch` runs up to 512 steps in one call: `{"tool": ..., arguments}` steps and `expect`
guards. `{"expect": "node", "target": ..., "state" | "value" | "exists": ...}` checks the
tree at that point; `{"expect": "visual", "target": ..., "state": "hover", "drawn": true}`
checks what is drawn. The reply holds one line per step and ends `ok: N steps`; a failure
carries every step so far as JSON (`{"steps":[{"step","tool","ok","text"}]}`) and names the
steps not run. A batch holds at most 64 MiB of images and 4 MiB of text, and cannot hold a
batch. `--mcp-script <file.jsonl>` runs a file of such steps, one JSON object a line (`#`
lines skipped, at most 4 MiB), as one batch inside the program.

## See also

- [GUI.Forms MCP tools](mcp-tools.md)
- [GUI.Forms MCP limits and failures](mcp-limits-and-failures.md)
- [GUI.Forms AI mode](ai-mode.md)
