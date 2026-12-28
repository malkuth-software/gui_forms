(layout)=
# GUI.Forms layout

Layout in GUI.Forms is a two-phase retained pass, measure then arrange, over
the controls marked for it. It runs at the frame's settle step, at a
geometry read outside an update scope, and when the outermost update scope
closes; a write never runs it. Three
containers lay their children out by the rules of CSS: `FlexPanel` (Flexbox),
`GridPanel` (Grid) and `BlockPanel` (block and inline flow). Each one holds a
subset of the CSS properties and is checked against Chromium. The other
containers keep the Windows Forms model of absolute bounds, Dock and Anchor,
and every container shares one base `Control` policy.

## Flow first

A GUI.Forms window places its controls by flow: a CSS container puts each
child, and each child takes its natural size from its content, measured with
the window's text engine. A form gives no control a position, and a size
only where the design needs one, in the child's `item-style`. A translation,
a larger text scale or right-to-left text then reflows the window instead
of clipping it.

```xml
<form xmlns="urn:gui-forms:form:1" id="rename.window" text="Rename"
    client-size="content" accept-button="rename.ok" cancel-button="rename.cancel">
  <grid-panel id="rename.root" padding="16"
      style="grid-template-columns: auto 1fr; grid-template-rows: auto 1fr auto; gap: 0.5rem 0.75rem">
    <label id="rename.caption" text="New name"/>
    <text-box id="rename.name"/>
    <span anchor="1 0" columns="2"/>
    <span anchor="2 0" columns="2"/>
    <text-box id="rename.notes" multiline="true" cell="1 0"/>
    <flex-panel id="rename.actions" cell="2 0"
        style="justify-content: end; column-gap: 0.5rem">
      <button id="rename.ok" text="Rename"/>
      <button id="rename.cancel" text="Cancel"/>
    </flex-panel>
  </grid-panel>
</form>
```

- The caption column is as wide as its text; the name box takes the rest.
- The multi-line notes box fills the space its row and columns assign.
  Its natural size (20 × 2 `ch`) is only a floor, used where the grid has
  no definite height ([Natural sizes](#natural-sizes-of-the-stock-controls)).
- The buttons take their text's width and end at the trailing edge, the
  left edge right to left.
- `client-size="content"` sizes the window to the grid's max-content size
  and sets the window's minimum size from the grid's min-content width. It
  is measured once, when the window is made (`Window::size_client_to_content`),
  before a host shows it.

A child of a CSS container that writes `bounds` is refused (E822): its
size is `item-style="width: 90px; height: 28px"`, or nothing. The text-scale
overflow test loads every form in these docs and the examples at text scales
1.0, 1.5 and 2.0, left to right and right to left, and requires no overflow
record.

### Absolute placement

Coordinates are the opt-out, for a composition that is a picture: an
instrument face, a port of a Windows Forms designer file, a game board. A
`Panel`, `GroupBox`, their scaled kinds, a `TabPage` and a `UserControl`
place their children by `bounds`, `dock` and `anchor`, as Windows Forms
does ([The Windows Forms containers](#the-windows-forms-containers)). The
container writes it:

```xml
<panel id="dial.face" placement="absolute">
  <radial-gauge id="dial.speed" bounds="0 0 112 112"/>
  <label id="dial.unit" text="kn" bounds="40 80 32 20"/>
</panel>
```

`placement="absolute"` is the only value and changes nothing at run time;
it is refused on a CSS container (E823). The docs, the examples, the
templates and the mockups write it wherever they place by coordinates, and
the example lint (`tools/check_example_placement.py`) fails on one that
does not. In C++ the same mark is a `// placement: absolute` comment on
or on the line above a `set_bounds` or `set_requested_bounds` with literal
coordinates.

## Coordinates and units

All layout runs in logical pixels. The window has a `scale` (1.0, 2.0, and
fractional values on Windows and Linux) that converts logical pixels to device
pixels at paint time. Controls never see device pixels except through the
`Painter`.

Layout is identical at every scale. Arranged bounds are unsnapped logical
doubles. The painter snaps each edge to a device pixel, so neighbors share
an edge with no gap or overlap.

Bounds are `Rect{x, y, width, height}` in the parent's client space:
- `requested_bounds` is what you set;
- `arranged_bounds` is what the last layout produced;
- `absolute_bounds` is in window client coordinates.

Reading arranged or absolute geometry outside an update scope runs the
layout read barrier: the window settles and lays out what is marked before
it returns ([Update scopes and dirtiness](update-scopes-and-dirtiness.md)).

### Spacing names

A gap between or around controls is named by what the two things are to
each other ({src}`include/gui_forms/layout/spacing/spacing.hpp`). Each name
is a fixed length in logical pixels, set by GUI.Forms and not by a theme.

| Name | The two things are | Value |
| --- | --- | --- |
| `optical` | a glyph and its box, a correction | 2px |
| `part` | parts of one control: icon and label, title and description | 4px |
| `related` | controls that work together: OK and Cancel | 8px |
| `group` | items of one group: fields of one section | 12px |
| `groups` | separate groups in one section | 16px |
| `section` | sections of a page | 24px |
| `region` | major regions | 32px |

- A name reads the same length wherever it is admitted: a layout style
  (`column-gap: group`, `row-gap: related`,
  `width: calc(100% - region)`), a geometry length, and a form's insets
  and size attributes (`padding="related"`, `margin="part group"`).
- Names follow the display scale like every logical length. They do not
  follow the root font size or the text scale: those size text only.
- Equal gaps mean equal relationships.
- Inside before outside: a control's padding is its own, the gap between
  controls is the parent's, and a control placed in a padded container
  adds no second inset. The layout audit reports a doubled one
  ([Alignment audit](#alignment-audit)).

## Base policy on every control

Every `Control` carries the inputs the containers consume:

| Input | Meaning |
|---|---|
| `requested_bounds`, `set_bounds(rect, BoundsSpecified)` | Authored position and size; partial masks update only x, y, width or height atomically |
| `minimum_size`, `maximum_size` | Hard clamps applied after measure |
| `margin`, `padding` | Outside and inside spacing in logical pixels, finite and nonnegative |
| `auto_size`, `auto_size_mode` | Grow-only or grow-and-shrink to the preferred size |
| `dock`, `anchor` | Edge-relative placement inside the parent |
| `right_to_left` | Windows Forms' RightToLeft: `no`, `yes` or `inherit` (see [Right to left](#right-to-left)) |
| `visible` | Hidden children take no space in any container's layout |

A parent assigns a child a private layout slot; it never overwrites the
child's authored `requested_bounds`. That is why repeated layout and resize
are stable: the authored input is still there to measure from.

## The measure contract

A container asks a child for its size with a `LayoutConstraint`: one
`AvailableExtent` per axis, which is one of four kinds:
- `definite`: exactly this extent;
- `at_most`: no more than this extent;
- `min_content`: the narrowest the child can be without overflowing;
- `max_content`: the width the child takes with no limit.

`Control::measure_for_layout(constraint)` is the entry the containers use.
It keeps four answers per control: one min-content width, one max-content
width and the two most recent other queries. Each answer is stamped with
the control's measure generation, and any measure invalidation of the
control advances the generation, so an answer never outlives the change
that made it stale. A clean control is asked the same question again at
no cost.

A miss calls the protected virtual `measure_intrinsic(constraint)`. The
base answers with the control's preferred size, for both content kinds,
because most controls cannot rewrap. `Label` overrides it:
- its min-content width is its widest word;
- its max-content width is its widest unwrapped paragraph.

### Natural sizes of the stock controls

A stock control placed in a CSS container with no `bounds` takes a natural
size measured with the window's text engine, as the equivalent HTML
element does. A requested extent wins on its axis.

| Control | Natural width | Natural height |
|---|---|---|
| `TextBox`, single line | `columns` (default 20) × the font's `ch` advance, plus insets | one line plus insets |
| `TextBox`, multi-line | fills the space its container assigns; where the container has no definite size, `columns` × `rows` (default 20 × 2) | as for width |
| `MaskedTextBox` | the mask's positions in `ch`, or the editor's columns | one line |
| `RichTextBox` | fills, like a multi-line `TextBox`; otherwise 20 `ch` | otherwise two lines below the bar |
| `ComboBox` | the widest item or placeholder, or 20 `ch`, plus the button | one line |
| `NumericUpDown`, `DomainUpDown` | the widest of the range's ends as shown, or of the items, plus the spin column | one line |
| `DateTimePicker` | the widest of a few wide dates in its format, plus the check box and button | one line |
| `ListBox`, `CheckedListBox` | the widest item, or 20 `ch` | four rows of `item_height` |
| `TreeView`, `ListView`, `TreeListView`, `DataGridView`, `ObjectView` | 20 `ch` and a scroll bar | eight lines |
| `Button`, `CheckBox`, `RadioButton`, `LinkLabel` | the measured text and image, plus padding | the measured lines |

`TextBox.field_sizing` selects the rule. `fixed`, the default, sizes the box
from `columns` and `rows`, so typing never resizes it. `content` sizes it to
the text it shows, or to the placeholder while it is empty (CSS
`field-sizing: content`).

A multi-line `TextBox` and a `RichTextBox` fill their slot when the child
has no item record of its own (`Control::fills_layout_slot()`):
- `FlexPanel` gives the child `flex-grow: 1` and `align-self: stretch`;
- `GridPanel` stretches it on both axes where its self alignment is `auto`;
- `BlockPanel` gives it `height: 100%`, which takes a definite panel height
  and reads as `auto` otherwise.

An item style set for the child replaces this default. The min-content size
is a floor of one line and one `ch` plus the insets, so the box never
collapses to nothing.

A window resize marks for measure the controls whose available extent
changes: each control reached on a changed axis through ancestors that
request no extent on that axis. The marking stops at a CSS container, which
asks its children by constraint, so below it only a child whose constraint
changed misses its cache and measures again.

Two predicates bound how far a change travels. Both are `true` by default,
so by default a measure change reaches every ancestor:
- `size_depends_on_content()`;
- `sizes_children_from_content()`.

A measure invalidation stops at the first ancestor for which neither
holds. That ancestor is marked for arrange only.

## The CSS containers

The three CSS containers take the property names and the initial values of
CSS. The typed records are in {src}`include/gui_forms/layout/style/layout_style.hpp`.
Each container has container properties, written like any property, and one item
record per child, set with `set_item_layout(child, record)` and dropped
when the child leaves. A child's own `margin` is its CSS margin, and its
`minimum_size` and `maximum_size` also bound it. Lengths are logical pixels.
Percentages are of the container's content box, and `calc()` of a length
and a percentage is exact.

Units and functions:

- `px`, logical pixels.
- `em`, the element's own font size: a child's for its item record, the
  panel's for its gaps and tracks.
- `rem`, the font size of the window's root control. Density follows the
  root font size: a form written in `rem` scales with it, and a change of
  the root font size lays out again only the panels whose records use
  `rem`.
- `ch`, the advance of `0` in the element's font.
- `dpx`, device pixels: a physical length, a whole number from 1 to 64 that
  stays that many device pixels at every display scale (a seam's width, a
  hairline's inset). Every other unit is scaled. A `dpx` length stands
  alone, never in `calc()`, `min()`, `max()` or `clamp()`, and a display
  scale change lays out again only the panels whose records use it. The
  form compiler lists each one as an audited exception (`note: physical
  length`).
- `calc()` sums and scales these and percentages; `min()`, `max()` and
  `clamp(lo, value, hi)` bound them. `clamp()` is `max(lo, min(value,
  hi))`, so `lo` wins over `hi`. A bounded length holds at most 16 terms.
- `aspect-ratio: <w> / <h>` gives an `auto` width or height the other,
  definite size through the ratio.
- The logical sizes, insets, margins and paddings (`inline-size`,
  `inset-inline-start`, `margin-block`, ...) map to the physical ones in
  horizontal writing; the inline sides follow the panel's layout
  direction, so `inset-inline-start` is the right inset right to left.

`display: contents` on a child's `item-style` (a `FlexPanel`,
`GridPanel` or `BlockPanel` child of a flex or grid panel) removes the
child's box: its visible children are the outer panel's items in its
place. It keeps its place in the semantic tree and paints nothing of its
own; hit testing passes through it to its children.

Grid track lists name their lines: `grid-template-columns: [side] 10rem
[main-start] 1fr [main-end]`. An item style admits no placement lines: a
child is placed by `area`, which names a `span` of the grid (E814
otherwise), or by `cell="row column"`, and a `span` fuses cells from its
anchor.

`FlexPanel`
: CSS Flexbox, as in Flexbox section 9.
  - Container properties: `flex_direction`, `flex_wrap`, `justify_content`,
    `align_content`, `align_items`, `row_gap` and `column_gap`.
  - Item record: a `FlexItemLayout`, holding `flex` (grow, shrink, basis
    and `order`), `align_self`, width, height and their minimums and
    maximums, and `auto` margins.
  - An item's automatic minimum size is its content's minimum.
  - Items align on their first baseline with `align-items: baseline`.
    Every stock control that shows text answers a baseline from the text
    it paints, and a nested `FlexPanel`, `GridPanel` or `BlockPanel`
    answers its first baseline-bearing item's, as CSS defines for each
    container.

`GridPanel`
: CSS Grid.
  - Container properties: template columns and rows; automatic
    columns and rows; `auto_flow` (row or column, sparse or dense);
    `justify_items`, `align_items`, `justify_content`, `align_content` and
    the two gaps.
  - Tracks: fixed sizes, `auto`, `min-content`, `max-content`, `fit-content()`,
    `minmax()`, `fr`, and `repeat()`, including `auto-fill` and `auto-fit`.
  - Item record: a `GridItemLayout`, which places the item by line numbers,
    spans or a named area, and sets its alignment and sizes.
  - Auto-placement follows Grid section 8.5. The track sizing algorithm
    follows sections 12.4 to 12.8, including spanning and flexible items
    and first-baseline alignment across a row.

`BlockPanel`
: CSS block and inline flow, without floats.
  - Block items stack with their vertical margins collapsed (CSS 2.1
    section 8.3.1):
    - between siblings;
    - through empty blocks;
    - through a nested `BlockPanel` that is not a formatting-context root.
  - Item record: a `BlockFlowItemLayout`, whose `inline_block` level marks
    an atomic inline item. Runs of inline items break into line boxes and
    align by `text_align`, with `vertical_align` of `baseline`, `middle`,
    `top` or `bottom` against the container's `line_strut`.
  - An inline item sits on its line by its last baseline. In an item style,
    `display: inline-flex` on a `FlexPanel` child and `display: inline-grid`
    on a `GridPanel` child make it an inline item that sits by its first
    baseline, as in CSS. The element chooses the container, so each display
    is admitted only on its own panel.
  - `auto` horizontal margins share the free space.

```cpp
std::shared_ptr<gf::FlexPanel> row =
    gf::make_control<gf::FlexPanel>(gf::StableId("row"));
// ... add three children ...
gf::FlexItemLayout one_share{};
one_share.flex.grow = gf::FlexFactor{1.0};
gf::FlexItemLayout two_shares{};
two_shares.flex.grow = gf::FlexFactor{2.0};
(*row).set_item_layout(*narrow, one_share);
(*row).set_item_layout(*wide, two_shares);
// In a 100 px row, a fixed 20 px child keeps its width, and the other two
// share the remaining 80 px one to two from their 10 px bases.
```

Each CSS container provides three inspection calls:
- `layout_snapshot()` returns the solver's records: a flex item's base,
  hypothetical and final sizes and its lines, the grid tracks with their
  base sizes, growth limits and positions, and the block line boxes with
  their baselines;
- `layout_outcome()` (`GridPanel` and `BlockPanel`) reports a layout that
  was refused;
- `item_positioning(child)` reads a child's positioning.

Each panel admits its own declarations in `style`, and its children's
`item-style` admits its own; a declaration it does not admit refuses the
style.

A form chooses the container. Its `style` attribute and the children's
`item-style` attributes set layout, and a theme stylesheet can give the
panel's class a colour. For example, a wrapping row of actions, each at
least 90 px wide, with a seam between neighbours:

```xml
<flex-panel id="actions" classes="actions"
    style="flex-wrap: wrap; row-gap: 0.375rem; column-gap: 0.5rem; place-content: start center">
  <seam name="between" gaps="columns"/>
  <button id="actions.back" text="Back" margin="0" item-style="min-width: 90px"/>
  <button id="actions.next" text="Next" margin="0" item-style="min-width: 90px"/>
</flex-panel>
```

```css
flex-panel.actions {
  color: role(muted-ink-on-paper);
}
```

Spacing is the form's. A gap is a layout length (`px`, `em`, `rem`, `ch`,
`dpx`) or a spacing name; a theme
sets no lengths, so density follows the theme's root font size through
`rem`. A theme rule that defines `--row-gap` or `--column-gap` is dropped
with W107, and a `var()` in a gap is refused with E405.

`place-content` sets `align-content` then `justify-content` on a FlexPanel
or GridPanel. One value supplies both. A later longhand replaces only its
own value. A program can change the same layout with the panel's property
cells or replace the entire inline style with `set_property_value("style", ...)`.

### Draft CSS

`flex-wrap: balance` comes from the CSS Flexbox Level 2 draft. GUI.Forms
follows the draft text; no Chromium reference box checks it
([Verified against Chromium](#verified-against-chromium)).

`flex-wrap: balance` keeps the ordinary number of lines and chooses breaks
that minimize the sum of squared unused lengths before flex growth. Four
equal buttons that fit three across split two and two. Unequal buttons
are balanced by width, or by height in a column. Ties fill the earlier
lines first. Combine it with `wrap-reverse` for reversed line stacking.
The same keywords work in `flex-flow`. Ordinary `wrap` remains the cheaper
greedy policy. The balanced pass reuses solver storage and takes
O(n log n) time.

### Geometry

A panel's **geometry** is the shapes that belong to its layout rather
than to any control: wells, seams, folds, shelves and reliefs. The form
declares each one as a child element of the panel, placed only relative to
the layout; the theme styles it as a part and sets none of its lengths.
GUI.Forms GeometryStore resolves the shapes after the panel's layout and
skips the work when the layout did not change; they paint behind the
children, take no hit tests and never feed back into the layout.

| Kind | Placement | Draws |
|---|---|---|
| `well` | `fill="content"`, `area="<grid area>"` (GridPanel), `around="<ids>"` | a recessed region |
| `seam` | `between="<id> <id>"`, `edge="top\|bottom\|start\|end"`, `gaps="rows\|columns\|both"` | a line in a gap or along an edge |
| `fold` | `from=` and `to=` each `[<id>:]<point> [<n>%]` | a crease between two layout points |
| `shelf` | `line="<n>"`, `under="<ids>"` | a ledge under a flex, grid or block line |
| `relief` | `for="<id>"` | a raised or sunk face behind one child |

A point is `top-start`, `top`, `top-end`, `end`, `bottom-end`, `bottom`,
`bottom-start`, `start` or `center`; `start` and `end` follow the
panel's direction. An id names a direct child; `around` and a fold's end may
also name an earlier well. `width` (a seam's thickness, a shelf's ledge,
a fold's stroke), `depth` (a relief or well's seat) and `outset` are form
lengths in `px`, `em`, `rem`, `dpx`, `%`, a spacing name or a unitless `0`. A seam between gaps is centred in each
gap and clipped to it: in a flex row, a column seam stops at its own line,
and a row seam runs between lines. `classes` and `name` select the object
in a theme:

```css
flex-panel seam.between { color: role(muted-ink-on-paper); }
```

E824 refuses a geometry element with an authored coordinate (`x`, `y`,
`left`, `top`, `bounds`, `points`, a fold end written as numbers), a
placement its kind or its panel does not admit, or a reference to anything
but a child. A theme declaration of a length on a geometry object is
refused with W107. The `row-rule` and `column-rule` properties are
refused, in a form's style and in a theme, with a detail naming the
`<seam gaps="rows|columns">` that replaces them. The inspect tool's
`geometry` section lists a panel's objects, where its last layout placed
each, and each child's relation facts.

**Relation facts.** After its geometry resolves, the panel writes each
child a fixed record, whether or not it declares any geometry object: the innermost well holding its border box and how
many do (to 4); for each side, whether it is joined to a sibling (margin
boxes in contact, gap 0), meets a seam in the gap beyond it, meets a
well's boundary, or is free; the shelf it sits on (its line's, or one
naming it); and the first fold whose path crosses its border box. The
theme reads the record as states, so a fact rule takes paint only, and an
arrangement property in it is refused with W107 as in any state rule:

```css
flex-panel button:edge(end, joined)::part(face) { border-radius: 0; }
button:within(well):depth(2)::part(face) { background: #202020; }
```

A changed record marks the child's paint, never its layout, and facts are
written only when the layout or the geometry changed. Beyond 256 children
a panel compares each child's edges with its neighbours in layout order
only. A named well (`:within(#mix)`) is not matched; put a class on the
controls instead.

### Pairs and runs

A **pair** is a caption beside its field; a **run** is members that fill
a void. Neither is a control: the container keeps a record over its own
children (`ContainerControl::pair_children`, `run_children`;
{src}`include/gui_forms/controls/layout_operators.hpp`) and lowers it in
its own layout, in the same pass and in linear time. A form writes them
as `<pair>` and `<run>` (see [Forms](forms.md)).

```xml
<grid-panel id="lamp.fields" style="grid-template-columns: auto 1fr; column-gap: related">
  <pair>
    <label id="lamp.tint.caption" text="&amp;Tint"/>
    <color-value-editor id="lamp.tint"/>
  </pair>
</grid-panel>
```

- **The lead column.** Every pair of a container shares one lead column,
  as wide as its widest lead's max-content margin box. In a `GridPanel` the
  lead takes column 1 and the subject column 2 of a row, unless their item
  styles place them; in a `FlexPanel` column the lead stands in a column
  before its subject (the subject starts after the column and the panel's
  `column-gap`, and is at least as tall as the lead); in a `FlexPanel` row
  the two are items side by side. Leads align to their subjects' first
  baselines. Right to left, the column is on the right.
- **Lead scope.** A `LeadColumn` shared by several containers
  (`share_lead_column`, the form's `lead-scope="yes"`) gives every pair
  of all of them the widest lead of any. A change of its width lays the
  other containers out again in the same flush.
- **Names and keys.** A `Label` lead labels its subject
  (`Label::set_labelled_control`): its text is the subject's spoken name
  when the subject has none, and its mnemonic focuses the subject. A
  `FormLayout` row is the run-time form of a pair.
- **Theme facts.** The lead and the subject carry `:lead` and `:subject`,
  paint-only facts like the geometry's relation facts: a rule that reads
  one sets no font or size.
- **Runs.** A run's members lie along its `FlexPanel`'s main axis in
  document order; `distribute` gives the free space of their line to the
  members' main-axis auto margins: `left` packs them at the leading edge
  (CSS `justify-content: start`), `center` in the middle, `right` at the
  trailing edge (`end`), `justify` puts the first and last at the edges
  (`space-between`), `equispaced` gives equal space before, between and
  after them (`space-evenly`). Left and right are mirrored right to left.
  A run sets no gap and implies no contact. Each member publishes its
  position in the run and the run's size to assistive technology; a pair in
  a run is one member. While the panel's main axis is not the run's axis
  the members flow as plain items.

### Grid spans and placement

A `GridPanel` owns its **spans**: regions that fuse cells, each a
`GridSpan` ({src}`include/gui_forms/layout/grid_span/grid_span.hpp`) with an optional
name, an anchor cell (row first, zero-based) and its rows and columns. A
named span is a named area. A grid's `style` admits no
`grid-template-areas`: named areas are `span` elements. Each child's **placement** is one of three forms: automatic,
into a span by name, or at a cell. Two child properties write it, and
writing either replaces the other:

```cpp
gf::GridSpan footer{};
footer.name = "footer";
footer.anchor = gf::GridCell{.row = 2U, .column = 0U};
footer.columns = 3U;
const gf::GridSpanOutcome defined = (*table).define_span(footer);   // applied, or why not

(*table).area[*ok] = "footer";                                     // into the span named footer
(*table).cell[*title] = gf::GridCell{.row = 0U, .column = 0U};      // a single cell
const gf::GridCell at = (*table).cell[*ok].read();                 // the anchor of the region it occupies
(*table).area[*ok] = "";                                           // automatic again
```

- **Span edits validate first.** `define_span`, `remove_span` (by name or by
  anchor) and `set_spans` check the whole result and, on a refusal, change
  nothing and return the reason as a `GridSpanOutcome`: `overlaps` (two
  spans share a cell), `name_repeated`, `extent_invalid` (no rows or columns,
  or past 10,000 lines), `covers_placed_child` (a span would cover a cell a
  child is placed at, other than its anchor), `in_use` (a named span with
  children placed into it by name) and `not_found`. A span may lie past the
  explicit tracks; implicit tracks grow to hold it, as in CSS Grid.
- **Placement is checked when written.** The child must be a live direct
  child, an area must name a span, and a cell must not lie inside a span
  other than at its anchor. A child placed at an anonymous span's anchor
  occupies the whole region.
- **Several children in one region** stack in child order, as in CSS Grid.
  Unplaced children are auto-placed by `auto_flow`, a span counting as one
  region.
- **Alignment inside the region** is the child's own: `margin`,
  `minimum_size`, `maximum_size`, and the Control properties `justify_self`
  and `align_self`.
- **The item record's lines** are a third spelling: a `GridItemLayout` with
  any line that is not automatic makes the area and cell placement
  automatic, and writing `area` or `cell` makes the lines automatic.

In a form document, spans are `span` elements inside the grid, before its
children, and the placement is the child's `area` or `cell`:

```xml
<grid-panel id="app.layout" style="grid-template-columns: 1fr 1fr auto; grid-template-rows: auto 1fr auto">
  <span name="footer" anchor="2 0" columns="3"/>   <!-- named -->
  <span anchor="0 2" rows="2"/>                    <!-- anonymous: placed by its anchor -->
  <label id="app.title" cell="0 0" text="Title"/>
  <list-box id="app.items" cell="0 2"/>            <!-- the anonymous span -->
  <button id="app.ok" area="footer" text="OK"/>
  <text-box id="app.note"/>                        <!-- auto-placed -->
</grid-panel>
```

A span's name belongs to its grid, not to the document's stable IDs. Spans
that overlap, or a cell inside a span, are refused with E814
(`form_span_conflict`). `TableLayoutPanelCompat` keeps its own Windows Forms
algorithm (see below).

### Positioning

Every item record carries `positioning`: CSS's `position` (`PositionKind`
`static_position`, `relative` or `absolute`) and the four insets.
- A relative item is laid out in the flow, then offset by its insets
  without moving its neighbors.
- An absolute item leaves the flow. It takes no space, no grid cell and no
  place on a line, and it does not separate collapsing margins. It is
  placed afterwards by its insets, size and margins in its containing
  block. That block is the padding box of the nearest positioned box: the
  container itself when its parent positions it, otherwise a positioned
  ancestor, or the window's client area.

When an absolute item's containing block is not its parent, the window
records a `containing_block_not_parent` warning in
`Window::layout_diagnostics()`, once for each change of the block. When an
ancestor that moves the block is arranged, the item is arranged again in
the same pass.

### Limits

Every limit is checked before any storage is touched:
- a container holds at most 65,536 children;
- a grid axis has at most 10,000 tracks;
- grid auto-placement covers at most 1,048,576 cells.

A refused layout publishes no child bounds. `GridPanel` and `BlockPanel`
report the refusal through `layout_outcome()`.

Each pass is linear in the number of items, plus a sort when an `order` is
nonzero. The containers reuse their storage from pass to pass and do not
allocate per item.

At 10,000 children:
- changing one item's text costs one measure callback;
- resizing the container costs none for items whose constraint did not
  change;
- arranging again allocates nothing.

## The Windows Forms containers

`Panel`, `GroupBox`
: Absolute placement by `requested_bounds`, plus Dock and Anchor. A form
  marks such a container `placement="absolute"` ([Absolute
  placement](#absolute-placement)).
  - Dock consumes children in reverse z-order, backmost first, so that the
    topmost child receives the remaining fill area.
  - The order in which children were added differs from Windows Forms:
    `add_child` places the new child on top of its
    siblings, where Windows Forms' `Controls.Add` places it at the back. Both
    dock backmost first, so in add order GUI.Forms docks the first child
    added first and Windows Forms the last. Code ported from a Windows Forms
    designer file, which adds its controls in that reversed order, keeps its
    docking when it adds them in the opposite order, inserts each with
    `insert_child(child, child_count())` (at the back), or calls
    `send_to_back()` after each add.
  - Paint stays back-to-front, and hit testing front-to-back.
  - Both inherit retained scrolling from `ScrollableControl`.

`FlowLayoutPanelCompat`
: For Windows Forms migration: an imported `FlowLayoutPanel` becomes it.
  A form written for GUI.Forms uses `FlexPanel`.
  - It orders visible children left to right, right to left, top down or
    bottom up.
  - It honors child margins, container padding, optional wrapping and
    per-child flow breaks (the child property `flow_break`:
    `(*flow).flow_break[*child] = true;`).
  - Hidden children leave no gap.
  - It is Windows Forms' flow, not flexbox.

`TableLayoutPanelCompat`
: For Windows Forms migration: an imported `TableLayoutPanel` becomes it.
  A form written for GUI.Forms uses `GridPanel`.
  - Tracks are bounded rows and columns, sized as absolute, auto-size or
    weighted percent.
  - Cells are placed explicitly or by row-major automatic placement, with
    row and column spans and fixed, add-rows or add-columns growth.
  - It draws cell borders and reports its resolved tracks and any overflow.
  - Inside its cell, a child is placed by Dock, or by Anchor when its Dock
    is `DockStyle::none`. Anchor sets edge alignment, centering and
    stretching after margins.

`SplitContainer`, `MasterDetailView`
: Two panes with a draggable seam and stable panel and seam IDs. The seam is
  a real control and participates in focus and keyboard resizing.

`ScaledPanel`, `ScaledGroupBox`
: Children are placed in a caller-declared design coordinate space, and each
  slot is scaled proportionally into the arranged bounds. This suits fixed
  compositions that must survive resizing without per-child anchors.

`ResponsiveTrackPanel`
: Nested fixed, content-measured and weighted tracks with priority-authored
  collapse, for toolbars and shells that must degrade deterministically at
  small sizes.

## Right to left

`right_to_left` is Windows Forms' RightToLeft, a registered property:
`inherit` (the default), `no` or `yes`. The window's root is left to right
(No). A form document (`right-to-left="yes"`) or the property grid sets it,
and every control whose resolved value changes raises
`right_to_left_changed`. In C++ it is stored as `layout_direction`
(`LayoutDirection::inherit`, `left_to_right`, `right_to_left`); that name is
hidden from the property grid and serialization, and a form writing
`layout-direction` is refused (E820), naming `right-to-left` and the value
mapping. {src}`tools/migrate_right_to_left.py` rewrites `layout-direction`
as `right-to-left`.

- The CSS containers follow CSS's start and end model. A row starts at the
  right, grid column lines run from the right, and `start` and `end`
  alignment and the left and right insets resolve as CSS resolves them.
  Padding and margins stay physical.
- Dock, Anchor, requested bounds and the two compatibility containers
  mirror fully, as Windows Forms' `RightToLeftLayout` does:
  - the layout is computed left to right, then mirrored once, about the
    parent's child viewport;
  - `DockStyle::left` docks at the right;
  - an anchor to the left keeps its distance to the right edge;
  - a requested x is measured from the right;
  - padding and margins mirror;
  - flow and table panels start at the right.
- Left to right changes nothing.

Bidirectional text inside a text control is the GUI.Forms text engine's
([Text engine](text-engine.md)).

## Scrolling

`ScrollableControl` is the shared base for `Panel` and `ContainerControl`.
It has two scroll settings:

| `auto_scroll` | `has_scrollbars` | Behaviour |
| --- | --- | --- |
| true (default) | true (default) | The content scrolls when it overflows; a bar stands beside the viewport on each overflowing axis and on no other. |
| true | false | Autohide: the bars take no space and show over the content's bottom and right edges while it scrolls, hiding 0.9 s after it stops; a held thumb, arrow or track keeps them. |
| false | either | Windows Forms' `AutoScroll = false`: no automatic bars; `set_hscroll` and `set_vscroll` show them by hand. |

- Windows Forms' `AutoScroll` is false by default; here it is true. A port
  that relies on Windows Forms' default writes `auto_scroll = false` where content
  must clip instead (see
  [For Windows Forms developers](for-windows-forms-developers.md)).
- The anchors are fixed at upper and inline start: upper left, and right
  to left upper right. When the content or the viewport changes size the
  scroll position, measured from the content's top and inline start, is
  kept, clamped to the new range: the upper inline-start content point
  stays put.
- `auto_scroll_margin`, `auto_scroll_min_size` and
  `auto_scroll_position` determine a two-axis content extent.
- Child requested bounds stay in content coordinates and never drift as the
  view scrolls.
- The bars are the control's overlay: they paint above its children,
  within its clip, on every host (see
  [Painting and damage](painting-and-damage.md#the-frame)). Shown bars
  stand outside the child viewport, so descendants cannot paint or receive
  hits there. Autohide's bars stand over the viewport's edge while they
  show: they paint over any child there and take its hits, the pointer's
  and touch's. Showing or hiding them repaints only their strips.
- Scroll operations that notify report their type, orientation and old and
  new values. Programmatic `scroll_to` and `scroll_by` default to
  `notify = false`.
- `scroll_control_into_view` honors each target's `auto_scroll_offset`.
- A scrolled right-to-left parent moves its content toward the left as it
  scrolls.
- Multiline `TextBox` reports its document extent through the same base, so
  a text box gets real scroll bars rather than private offsets.

The three CSS containers scroll with `auto_scroll` and size to fit their
content with `auto_size`.

A control that paints scrolling content of its own, with no children to
measure (a page of flowed text), overrides `paints_scrolled_content` to
return true and `painted_content_extent` to return the extent of what it
paints. The base `arrange` scrolls over the larger of that extent,
`auto_scroll_min_size` and the children's extent, so the scroll position
holds across arranges. Flow the content in `arrange` before calling the
base `arrange`, and only when the width or the content changed; answer
`painted_content_extent` from the flow you keep. Do not put the position
back with `scroll_to` from `arrange`: moving the position marks the
control for another arrange, and the window reports it as
`scroll_in_own_arrange` (see [Retained layout](#retained-layout)).
[Scrolling content you paint](custom-controls.md#scrolling-content-you-paint)
shows it in a whole control.

## Custom layout

[Custom controls](custom-controls) walks through a whole custom control: a
layout kept and keyed by its inputs, paint and input that only read it, and
the tests that prove it. A custom control overrides two hooks:

```cpp
gf::Size measure(gf::Size available) override;        // report preferred size
void arrange(gf::Rect final_bounds) override;         // place children
```

To give a container different answers for min-content and max-content, a
control can also override `measure_intrinsic(const gf::LayoutConstraint&)`.

Keep `measure` free of retained mutations: read children's preferred sizes
and your own properties to compute a size. Mutations can request another
pass. A layout that keeps invalidating itself is stopped; see
[Retained layout](#retained-layout) below.

In `arrange`, call `arrange_self(final_bounds)` to commit your own geometry,
then `set_child_layout(child, rect)` to assign each child's layout slot.
Calling the child's `set_bounds` changes its authored `requested_bounds`,
even during arrangement; it is not a layout-slot assignment.
Do not call a child's `arrange` yourself: the layout pass arranges each
child from its slot afterwards, so a direct arrangement would be undone.
While the pass arranges your control, arranging any other control of the
window is refused, changes nothing, records an `arrange_outside_slot` error
in `layout_diagnostics()` and counts in `layout_arrange_refusals`.

Declare the layout effects of your properties with `invalidate_declared`
(see [Update scopes and dirtiness](update-scopes-and-dirtiness)), so that
changing a property re-measures only when it has to.

## Retained layout

What a control's layout depends on, how the window places a moved control
without arranging it, and how a control keeps a long text layout are in
[GUI.Forms retained layout](retained-layout.md). A control does not
invalidate its own layout from `measure`, `arrange`, `on_layout` or
`on_paint`; work done out in `arrange`, such as a scroll position kept
across a new flow, is applied within that arrange. The window enforces this
in every build:

- A control that invalidates its own layout from its arrange is arranged
  again once in the same flush. If it does it again in the same bounds,
  the flush stops arranging it, keeps the geometry its last arrange left,
  and records `layout_loop`.
- A flush runs at most four passes. When layout is still dirty after the
  fourth (`bounded_pass_limit_hits`), every control still dirty is
  recorded as `layout_not_converged` and its request is dropped: the
  window shows the last layout it reached. It does not lay out again at
  every frame or every geometry read; the control is laid out again when
  something invalidates it.
- A control that invalidates its own layout from `measure` is recorded
  as `layout_invalidated_in_measure`, a layout invalidation while the
  window paints as `layout_invalidated_in_paint`, and a `ScrollableControl`
  moving its own scroll position from its arrange as
  `scroll_in_own_arrange`.
- Finding the control under the pointer for a tooltip reads the kept
  layout and flushes none.
- Nothing lays out while the frame describes or draws. A geometry read then
  reads the committed geometry, and a layout mark waits for the next frame.

Each of these is recorded once per control in `layout_diagnostics()`
(an error naming the control's stable identity) and written once to the
standard error stream as `gui-forms: layout diagnostic <code>: control
'<id>'`. A control that trips one breaks the rules above; fix the control.

To prove it in your own tests, call `measure_pointer_motion`
({src}`include/gui_forms/layout/diagnostics/pointer_motion_probe.hpp`): open
the largest content your application ships, scroll to its middle, and check
that 100 pointer moves over it lay out nothing
(`PointerMotionCost::lays_out_nothing`, from the window's `measure_passes`,
`arrange_passes`, `controls_measured`, `controls_arranged` and
`read_barrier_flushes`). A hover handler that changes another control's
layout, such as a status bar's text, shows up as that control's arrange;
measure over an area where it does not fire, or compare `controls_arranged`
with what you expect.

## Content that arrives later

A picture fetched from a site, or decoded off the window's thread, comes
after the first layout. As an HTML `img` with `width` and `height` reserves
its box before the file arrives, a GUI.Forms picture's box is decided by its
parent, so the picture's arrival changes what is drawn there and nothing
else.

1. **The parent sizes the box.** A flex item's or grid track's size, a fixed
   size, or `aspect_ratio` on the item's layout style
   ({src}`include/gui_forms/layout/style/layout_style.hpp`) from dimensions
   that are known or declared ahead (the picture's own, written into the
   form, as an `img`'s attributes are). A gallery or a preview pane of
   pictures of any shape gives each one the same box, a track of the grid,
   and lets the picture fit into it.
2. **The picture fits into the box.** `PictureBox`'s size modes place it:
   `zoom` is CSS's `object-fit: contain`, `stretch_image` is `fill`. A
   picture drawn at another size than its own is scaled where it is drawn.
   The fitted decode, `SurfaceRoot::load_png_async(owner, file,
   PictureFitTarget, loaded)`, decodes it once on the shared pool straight
   to the box's device pixels (`PictureFit::stretch`, `contain` or
   `cover`), so every paint copies it one to one; `fitted_picture_extent`
   gives the size it arrives at. A new box, after a resize or a change of
   display scale, is one more fitted decode from the encoded file.
3. **The arrival repaints only that box.** A decode bound to its owner
   calls back on the window's thread, and the owner repaints itself. On
   the web, a file asked for on a control's behalf,
   `SurfaceRoot::request_page_file(owner, path, loaded)`, is handed to that
   control alone. A plain `request_page_file` is for content that changes
   what is measured, such as a font or a language: its arrival lays out
   every window.
4. **Only a box sized by its content lays out again.** A `PictureBox`
   whose image changes measures itself again. Outside `auto_size` its
   measure is its requested size, the same as before, so nothing else lays
   out. With `auto_size` its size follows the picture, the changed measure
   marks its parent, and that branch lays out again, as any child whose
   measure changes does ([retained layout](retained-layout.md)).

## The visible-area guarantee

No content is outside its viewport unless the viewport's owner answers that
overflow, and the window records every overflow:
[GUI.Forms visible-area guarantee](visible-area.md).

## Alignment audit

`audit_layout(root, options)` ({src}`include/gui_forms/controls/layout_audit.hpp`)
checks a window's committed layout; the automation's `inspect` section
`alignment` runs it over the window, and tests call it. Each finding names
the two controls and the owner that sets the value: the fix is at that
owner, never an offset.

| Finding | What it is | Owner |
| --- | --- | --- |
| `edge_misaligned` | Siblings meant to share an edge differ by one device pixel or more: a container's pair leads, its subjects, a FlexPanel column's start-aligned items | the member whose margin differs, else the container |
| `gap_mismatched` | One gap declaration resolves to different spacing between consecutive packed items of a FlexPanel line (runs, auto margins and space distributions excepted) | the item whose margin widens the gap, else the panel |
| `inset_doubled` | A padded container placed on a padded container's content edge, on the same side | the inner container |
| `line_doubled` | Two regions both draw the line of an edge they share | the edge's owner |

### A hairline belongs to one boundary

Where two regions meet, exactly one draws the line between them: the
container holding both, when the region's edge lies on the container's own
line, or the earlier region in child order when they are siblings
(`shared_boundary_owner`). A `Panel` with a line border claims a line on
each side and draws only the sides it owns, so two bordered panels side by
side, or a bordered panel flush inside another, show one line on the shared
edge. Edges within one logical pixel (the keyline's width) of each other,
overlapping along the edge, are shared. A control that draws a boundary
line of its own answers `Control::claims_boundary_line` and
`draws_boundary_line`; the audit reports two regions that both draw one
edge's line.

## Instrumentation

`MetricsSnapshot` reports these counters:
- `measure_passes`, `arrange_passes`, `controls_measured`,
  `controls_arranged`, `measure_nodes_visited` and `arrange_nodes_visited`;
- for the measure cache: `measure_cache_hits`, `measure_cache_misses`,
  `maximum_measures_per_control_pass`, `layout_boundary_stops` and
  `layout_measure_clamps`.

Two patterns point to wasted work:
- a layout change that visits more nodes than it measures is traversing
  clean subtrees;
- a change whose arranged count equals the control count is laying out
  everything again: a mark wider than the change, such as
  `invalidate_subtree` where `invalidate` covers it.

## Verified against Chromium

The CSS containers are checked against a pinned Chromium, which runs only
when the reference boxes are captured, never inside GUI.Forms. The corpus
is in `tests/layout_corpus/` in the `malkuth-software/gui_forms_tests` repository.
- It holds 211 fixtures: flex, grid, block, positioning, the two
  compatibility containers, and 30 text fixtures whose leaves are
  `TextBlock`s laid out by the bundled text engine and faces.
- Every fixture runs at four viewports and two device scales.
- Every fixture whose layout depends on direction also runs right to left.
- Every text fixture also runs at a text scale of 150 %.
- `gui_forms_layout_corpus_tests` compares every box edge with Chromium's
  on every host:
  - box fixtures within 0.05 logical px;
  - text fixtures within 0.51 px per edge, and each text leaf's first
    baseline within 1.0 px.
- A known difference is recorded on its node with its reason, and the
  report lists it. The text fixtures have one: the line breaker follows
  UAX #14, which keeps `10-20` whole, where Chromium breaks after the
  hyphen.

## Not provided

- **CSS properties outside the subset.** These are not provided:
  - floats;
  - `inline-flex` or `inline-grid` outside a `BlockPanel` item style;
  - `subgrid` and masonry;
  - `span <name>` in grid placement, and named lines inside an automatic
    `repeat()`;
  - vertical writing modes;
  - `position: fixed` and `sticky`;
  - `var()`, `env()` and `attr()`: a theme sets no lengths, so a gap or
    a size is written in the form;
  - units other than `px`, `em`, `rem`, `ch`, `dpx`, `%` and `fr`.

  Reading a style refuses each of these by name, with a diagnostic.
- **Virtualizing containers.** A container lays out every child. Large data
  sets are not children: collection controls realize only their visible
  rows, through item systems such as `ObjectView` and `TreeListView`, and
  `VirtualRowsView` draws owner-drawn rows of varying height from a row
  count alone ([Working with controls](controls.md#large-row-sets)).
- **Per-monitor DPI policy inside the core.** The scale is a host fact the
  window is told.
- **Flow layout and Dock and Anchor.** `FlowLayoutPanelCompat` uses its own
  packing policy rather than the base Dock and Anchor rules. Table cells do
  support Dock and Anchor.

## Where it lives

- Base policy, measure and arrange: {src}`include/gui_forms/control/control/control.hpp`.
- The CSS containers: {src}`include/gui_forms/controls/flex_panel.hpp`,
  {src}`include/gui_forms/controls/grid_panel.hpp`,
  {src}`include/gui_forms/controls/block_panel.hpp`; their style records in
  {src}`include/gui_forms/layout/style/layout_style.hpp`; the solvers under
  {src}`include/gui_forms/layout/`.
- Scrolling: {src}`include/gui_forms/controls/scrollable_control.hpp`.

## See also

- [GUI.Forms retained layout](retained-layout.md)
- [GUI.Forms visible-area guarantee](visible-area.md)
- [Update scopes and dirtiness](update-scopes-and-dirtiness.md)
- [Custom controls](custom-controls.md)
