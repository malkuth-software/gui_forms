# Who walks the parts

A control's parts are written in two places and read by several walkers.
This page names each walker, what it reads and when it runs, in the order
of a frame ([Retained tree](../user/retained-tree.md#the-order-of-a-frame)).

## Where parts are written

- **The declaration.** `publish_part_geometry` fills one `PartGeometry` per
  part the type's anatomy declares, and `publish_realized_item_geometry` one
  per part of each shown row. `anatomy_states` gives the states. The
  settle samples both into the control's published facts. `drawn` and
  `drawn_states` on a record say where and in which states the routine draws
  a part that it publishes elsewhere; [Part differences](part-differences.md)
  lists them for the stock controls.
- **The specification.** In describe the control's routine calls
  `paint_part` once per part it draws. Each call is stored as an entry of
  the control's specification (`tracker::SpecifiedParts`, in the record's
  parts slot), with its text and key copied, between the commands the
  routine's other drawing calls record. Inside a `PartItemScope` the entries
  form the row's item piece.

## The walkers

| Walker | Runs in | Reads | Writes |
|---|---|---|---|
| The control's routine | describe | its declaration: `parts()`, `drawn_bounds()`, `drawn_state_set()` | its specification |
| The settle | settle | a state mark against the remembered specifications | a presentation or a description owed |
| The describe engine | describe | the controls owing a description, by slot | each chunk, from its specification, and its region |
| The present engine | present | the controls owing a presentation, by slot | each chunk again, and its region |
| The draw scan | draw | the kept draw order's entries under the repaint list | the frame batch |
| Published checking | describe and the handover | the entries against the declaration and the routine run again | nothing; a difference stops the process |
| Inspection and semantics | outside a frame | the declaration (`fill_part_geometry`, `parts()`, realized items) | nothing |

- **The routine** walks its own declaration and writes no geometry of its
  own: a type that declares `paint_declared_parts` keys every part and
  takes each rectangle and state set from the declaration.
- **The settle** walks no part. It compares a control's final states with
  the states its remembered specifications were described in (up to
  eight, keyed by the framework's states and the control's state set) and
  owes a presentation of one, or a description.
- **The describe engine** walks the bits of the controls owing a
  description, never the tree. For each it runs the routine and paints
  each entry through the theme's engine, which plans the part from the
  resolved product. The painter prepares the chunk's kept products
  (`prepare_commands`). Collect then puts the old and new extents on the
  repaint list.
- **The present engine** walks the bits of the controls owing a
  presentation (a transition, an ambient effect, an engine input, a
  variant) and records each again from its specification.
- **The draw scan** walks the kept draw order (one flat list per paint
  plane, in drawing order), skipping every subtree whose box misses the
  repaint list, and appends one item per chunk it reaches, clipped to the
  chunk's extent, to the frame batch, which the host painter draws in one
  call. It reads no part, runs no function of a control and lays nothing
  out. The parts reach the painter as the commands the describe engine
  recorded for them.
- **Published checking** (`GUI_FORMS_PUBLISHED_CHECKING=1`) compares every
  entry of a declaring type with its declaration, compares a remembered
  specification with the routine run again, and checks at the handover
  that no touch is pending and that every published fact equals the
  answer of the function it samples.
- **Inspection and semantics** read the declaration, never the
  specification: tools, the automation snapshot and the semantic tree see
  what the control publishes, whether or not it was painted.

The resolver walks no part. It keeps per control the recipes and part
plans it resolved (in the record's resolver slot), cleared when what the
control's parts are made of changes, and the engine reads them when it
plans a part.
