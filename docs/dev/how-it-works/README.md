# How GUI.Forms works: drafts

Draft pages on GUI.Forms' design, written for engineers who know Windows
Forms, WPF or Qt and for whoever ports an application from Windows Forms.
They are not part of the built site yet (`docs/conf.py` excludes this
folder) and each names the commit it was read at.

Start at [How GUI.Forms works](how-gui-forms-works.md).

| Page | Covers |
|---|---|
| `how-gui-forms-works.md` | seven layers, control flow, what each layer owns |
| `the-window-loop.md` | who owns a loop per host, native entries, collect, frame preparation |
| `order-of-events-in-a-window.md` | dispatch rules, pointer, focus and key order, against Windows Forms |
| `marks-and-frame-bits.md` | dirty kinds, where bits live, write, settle |
| `layer-order.md` | who names whom: a design structure matrix, how it is held, other toolkits |
| `generation.md` | paint items, keep policy, window plan, kernels |
| `live-surfaces-and-pacing.md` | buffer pool, pacing, placement, sub-surfaces, content surfaces |
| `surfaces-unified.md` | one model for every kind of surface; what is built, what is direction |

Every page ends with what was not read for it. Statements about other
toolkits are marked where they are general knowledge and linked where
they were checked.

Figures in `diagrams/` are generated: `python3 diagrams/make_diagrams.py`
writes every SVG beside itself. `stxlib-io-buffering.svg` belongs with
STXlib's I/O documentation and is kept here until it moves.
`layer-matrix.svg` is drawn from `diagrams/layer_matrix.json`, which is
`tools/check_layers.py`'s scan of a named commit. `decision-paths.svg` is referenced by no page yet. `control-flow.svg`
follows the cut form of string diagrams: lanes, processes as boxes,
wires as named nodes, ports where a wire leaves its lane.
