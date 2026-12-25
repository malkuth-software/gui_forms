# GUI.Forms retained layout

GUI.Forms keeps every control's layout. A control's layout runs when one of
its inputs changes, and the result is kept until an input changes again.
Events read the kept layout: a scroll, a hover, a timer or a frame never
runs layout by itself. This page says what the inputs are, what the window
does with them, and how a control with a lot of text keeps its layout.
Windows Forms lays out at each layout-affecting write unless `SuspendLayout`
is in force; GUI.Forms lays out a control only at the frame's settle step, or at a
geometry read, and only when an input changed. This page is the home of
the rules that enforce it.

[Layout](layout.md) describes the layout model itself (measure, arrange,
docking, flow and grid). [Update scopes and dirtiness](update-scopes-and-dirtiness.md)
lists the marks a property write makes.

## What a layout depends on

A control's layout has these inputs, and only these:

- **Its slot's size.** The width and height its parent gives it with
  `set_child_layout`, or the window's client size for the root. The slot's
  position is not an input.
- **Its own layout marks.** `invalidate(Dirty::measure)`,
  `invalidate(Dirty::arrange)` or `invalidate(Dirty::layout)`, made by its
  properties (declared with `invalidate_declared`), by a change of its
  content, or by a descendant whose measure changed.
- **Its fonts and text metrics.** A font, theme or text-scale change marks
  the controls that measure text; a new text metrics provider marks the
  whole window.
- **Its content generation.** What the control lays out: its text, its
  items, its children's measures. The stock controls that keep a layout
  key it on `layout_key()` (the property-write epoch, the control's layout
  revision, its client rectangle and its text scale); a control of your
  own keeps a generation it advances when its content changes.

Nothing else invalidates layout. In particular:

- **Scrolling is a translation.** A `ScrollableControl` moving its scroll
  position re-slots its children at the same size and a new origin. The
  layout pass places each child at the new origin without calling its
  `arrange`, and the viewport's pixels move by a copy where the surface
  accepts one. A smooth scroll is a run of such translations. A scroller
  with its own `arrange` keeps the copy when that arrange calls
  `arrange_scroll_viewport` and places its children at
  `scrolled_slot_shift(scroll_position())` added to their unscrolled slots.
  An arrange that calls neither it nor `ScrollableControl::arrange`, which
  calls it, repaints the viewport on every scroll step.
- **A sibling's change is a translation too** when it only moves the
  control: a slot that keeps its size places the control, and its
  subtree keeps its geometry.
- **Hover, press, focus and selection states** repaint. They do not mark
  layout.
- **Paint never runs layout.** A layout mark made while the window
  describes or draws waits for the next frame.

## What the window does

Marks are recorded at the write and decided at the frame's settle step,
when the frame lays out. The layout pass then visits only the controls whose subtree
holds a mark:

1. A control with its own measure mark is measured. A measure answered
   for the same constraint is kept in the control's measure cache, so a
   parent asking the same question again during its arrange is answered
   without a callback.
2. A control with its own arrange mark, or whose slot size changed, is
   arranged.
3. A control whose slot moved at the same size, and that holds no mark
   of its own, is placed: its origin follows the slot, its arrange is not
   called, and its children keep their geometry. `MetricsSnapshot::layout_placements`
   counts these.

Text measured during layout (`Control::measure_text_extent_utf8`) is kept
by the window under the text, the font and the provider's measurement
identity. Measuring the same text in the same font again returns the kept
extent without shaping. A new provider empties it.

The window enforces the rules in every build: a control that invalidates
its own layout from `measure`, `arrange`, `on_layout` or `on_paint` is
recorded in `layout_diagnostics()`, and a layout that does not settle is
stopped (see [Retained layout](layout.md#retained-layout)).

## Kept layout in a control

A control that computes something expensive in `arrange`, such as text
flowed into lines, keeps the result under the inputs it was computed from,
and computes it again only when one of them differs. The window already
skips the arrange when the inputs are unchanged; the control's own key
covers the case where the control is arranged for another reason (a
different slot height, say) and only part of its work depends on what
changed.

The example below is a page of long text: paragraphs of words, wrapped to
the page's width. Its inputs are the text, the width, the font and the
text metrics. Height does not change the line breaks.

```cpp
namespace gf = gui_forms;

class LongTextPage final : public gf::Control {
public:
    explicit LongTextPage(gf::StableId id) : gf::Control(std::move(id)) {}

    // A content change: the page's text. The mark runs measure and arrange
    // once at the next settle.
    void set_paragraphs(std::vector<std::string> paragraphs) {
        paragraphs_ = std::move(paragraphs);
        ++content_generation_;
        invalidate(gf::Dirty::layout | gf::Dirty::paint);
    }

    gf::Size measure(gf::Size available) override {
        flow(available.width);
        return {available.width, flowed_.height};
    }

    void arrange(gf::Rect final_bounds) override {
        arrange_self(final_bounds);
        flow(final_bounds.width);
    }

    void on_paint(gf::Painter& painter, gf::Rect) override {
        // Paint reads the kept lines; it never measures or flows.
        const gf::FontSpec font = text_font({});
        for (const Line& line : flowed_.lines) {
            painter.draw_text_utf8(line.origin, line.text, font, gf::Color::rgba(20, 20, 20));
        }
    }

private:
    struct Line final {
        std::string text;
        gf::Point origin;
    };
    struct Flowed final {
        std::uint64_t generation{};
        gf::FontSpec font{};
        double width{-1.0};
        std::vector<Line> lines;
        double height{};
    };

    // Flows the paragraphs into lines at `width`, unless the kept lines
    // were flowed from the same content, font and width.
    void flow(double width) {
        const gf::FontSpec font = text_font({});
        if (flowed_.generation == content_generation_ && flowed_.font == font && flowed_.width == width) return;
        flowed_.generation = content_generation_;
        flowed_.font = font;
        flowed_.width = width;
        flowed_.lines.clear();
        double y = 0.0;
        for (const std::string& paragraph : paragraphs_) {
            y = wrap(paragraph, font, width, y);
        }
        flowed_.height = y;
    }

    // Greedy word wrap of one paragraph from `y`; returns the y below it.
    // Each word's extent comes from measure_text_extent_utf8, which the
    // window keeps by text and font.
    double wrap(const std::string& paragraph, gf::FontSpec font, double width, double y);

    std::vector<std::string> paragraphs_;
    std::uint64_t content_generation_{1};
    Flowed flowed_;
};
```

What happens as the user works with the page:

- **Scrolling** it inside a `ScrollableControl`: the page is placed at
  each notch and each smooth-scroll frame; neither `measure` nor
  `arrange` is called, and paint replays the kept lines.
- **Hovering** a link in it: the page repaints the link; no layout.
- **Resizing** the window: the page's slot width changes, the window
  arranges it once per settle, and `flow` wraps again at the new width.
  Each word's extent is the window's kept one, so wrapping costs the
  line breaking, not the shaping.
- **Setting new text**: one measure and one arrange at the next settle.

## Proving it

The window's layout audit records what its layout pass runs:
`set_layout_audit(true)`, then drive the window, then `take_layout_runs()`
returns each measure and arrange it called (`LayoutAuditRun`: the control's
stable identity, the kind, and its size before and after). A test in the
GUI.Forms test suite (the `gui_forms_tests` repository) scrolls, hovers and
resizes every page and fails when a control's layout
ran while its inputs were unchanged:

- after scrolling, no control is arranged except the scrolled viewport;
- after hovering, no layout runs at all;
- after a resize, a control arranged again has a new size.

The GUI.Forms devkit's harness runs these checks over an application's
pages (`harness/layout_audit`). `measure_pointer_motion`
({src}`include/gui_forms/layout/diagnostics/pointer_motion_probe.hpp`) measures the
same for pointer motion over one piece of content.
