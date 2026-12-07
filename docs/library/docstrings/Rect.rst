A rectangle in logical units: an origin, a width and a height, as doubles.

`Rect` is the rectangle of every GUI.Forms geometry API: control bounds,
damage, clips, painter calls and window frames. It covers the half-open
area from `x` to `x + width` and from `y` to `y + height`, so two rectangles
that share an edge do not overlap. Its counterpart in Windows Forms is
`System.Drawing.RectangleF`, with doubles instead of floats. Control and
window geometry has no integer rectangle, because logical units become device
pixels only when drawn; rectangles in device pixels are separate types.

Properties
----------
empty
    Whether the width or the height is zero or negative. An empty rectangle
    contains nothing and has no area.
finite
    Whether all four fields are finite (no infinity, no NaN).
left
    `x`.
top
    `y`.
right
    `x + width`: the first coordinate past the rectangle.
bottom
    `y + height`: the first coordinate past the rectangle.
area
    `width * height`, or 0 for an empty rectangle.

Methods
-------
contains
    For a `Point`: whether the point lies inside, the left and top edges
    included and the right and bottom edges excluded. For a `Rect`: whether
    the other rectangle lies wholly inside, edges included. False when
    either rectangle is empty.
intersection
    The overlap of two rectangles, with zero width or height when they do
    not overlap on that axis. When one rectangle's span lies wholly within
    the other's on an axis, its own origin and extent are returned unchanged
    on that axis, so clipping a rectangle by a larger container gives back
    the same doubles bit for bit. Counterpart of `RectangleF.Intersect`.
united
    The smallest rectangle that holds both. An empty rectangle is ignored,
    so uniting with an empty rectangle returns the other one unchanged.
    Counterpart of `RectangleF.Union`, which does not ignore empty
    rectangles.

See Also
--------
Point : A position in logical units.
Size : A width and a height in logical units.
Insets : Distances in from each edge.
DamageRegion : A bounded set of rectangles to repaint.

Examples
--------
Clip one rectangle by another and test a point:

.. code-block:: cpp

   const gf::Rect row{0.0, 22.6, 300.0, 40.0};
   const gf::Rect viewport{0.0, 0.0, 300.0, 200.0};
   const gf::Rect shown = gf::Rect::intersection(row, viewport);   // == row, bit for bit
   const bool inside = shown.contains(gf::Point{10.0, 30.0});       // true
   const bool edge = shown.contains(gf::Point{300.0, 30.0});        // false: right edge excluded
