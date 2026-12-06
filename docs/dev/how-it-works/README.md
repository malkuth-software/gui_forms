# How GUI.Forms works

Pages on GUI.Forms' design, written for engineers who know Windows Forms,
WPF or Qt and for whoever ports an application from Windows Forms.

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
| `surfaces-unified.md` | one model for every kind of surface; what is built, what is not yet |

Statements about other toolkits are linked where they were checked and
marked where they are general knowledge.

Figures in `diagrams/` are generated: `python3 diagrams/make_diagrams.py`
writes every SVG beside itself. `layer-matrix.svg` is drawn from
`diagrams/layer_matrix.json`, which `diagrams/make_layer_matrix.py` writes
from `tools/check_layers.py`'s scan of a checkout. `control-flow.svg`
follows the cut form of string diagrams: lanes, processes as boxes, wires
as named nodes, ports where a wire leaves its lane.
