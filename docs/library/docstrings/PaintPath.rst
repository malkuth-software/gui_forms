An owned curved path built verb by verb: lines, quadratic and cubic Bezier curves and elliptical arcs, in open or closed contours.

`PaintPath` keeps two arrays, the verbs and the points they consume, and
`view` lends them to `Painter::fill_path`, `Painter::stroke_path`,
`paint_path_bounds`, `flatten_paint_path` and `trim_paint_path` as a
`PaintPathView`. A caller that keeps its own verb and point arrays passes a
`PaintPathView` over them instead and needs no `PaintPath`. The builder
validates nothing; `valid_paint_path` decides when the path is drawn, and an
invalid path draws nothing. Counterpart of Windows Forms'
`GraphicsPath` (`AddLine`, `AddBezier`, `AddArc`, `CloseFigure`), with
points in logical units and the fill rule given at the fill.

Methods
-------
reserve
    Allocates room for `verb_capacity` verbs and `point_capacity` points at
    once, so a long build does not reallocate.
clear
    Removes every verb and point and keeps the storage for the next build.
move_to
    Starts a new contour at `point`.
line_to
    Adds a straight segment from the current point to `point`. Without a
    current point (no `move_to` or `arc_to` before it in the contour) the
    path is invalid.
quad_to
    Adds a quadratic Bezier curve from the current point through `control`
    to `end`.
cubic_to
    Adds a cubic Bezier curve from the current point with the two control
    points to `end`. Counterpart of `GraphicsPath.AddBezier`.
close
    Joins the current point to the contour's start with a straight segment
    and ends the contour. A stroke joins there instead of capping.
    Counterpart of `GraphicsPath.CloseFigure`.

See Also
--------
Painter : Fills, strokes and clips paths.
SharedPaintPath : A path shared by owner, which a recording keeps without copying.
StrokeTrim : The part of a path a stroke keeps.

Notes
-----
Limits: a path holds at most 1,000,000 verbs and 3,000,000 points, and every
coordinate must be finite; a contour starts with `move_to` or `arc_to`; arc
radii are positive. A sweep beyond a full turn either way is held to one
turn.

Angles of `arc_to` are in degrees, measured clockwise from the +x axis in the
painter's y-down coordinates, and the ellipse's axes are the painter's axes.
In an open contour a straight segment joins the current point to the arc's
start.

Examples
--------
A rounded tab outline, stroked two units wide:

.. code-block:: cpp

   gf::PaintPath path;
   path.reserve(6, 10);
   path.move_to(gf::Point{0.0, 30.0});
   path.line_to(gf::Point{0.0, 8.0});
   path.arc_to(gf::Point{8.0, 8.0}, gf::Size{8.0, 8.0}, 180.0, 90.0);
   path.line_to(gf::Point{92.0, 0.0});
   path.cubic_to(gf::Point{98.0, 0.0}, gf::Point{100.0, 4.0}, gf::Point{100.0, 10.0});
   path.line_to(gf::Point{100.0, 30.0});
   const bool drawable = gf::valid_paint_path(path.view());   // true
   const gf::Rect bounds = gf::paint_path_bounds(path.view());
