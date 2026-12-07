The mapping from data values to painter coordinates over one plot rectangle, made from an x axis and a y axis.

`PlotTransform::make` validates two `Axis` values and the plot rectangle and
returns a transform that maps a data point to the painter's logical
coordinates and back. The x axis spans the rectangle's width and the y
axis its height. The axis's `side` sets its direction: an axis on the left
or right puts its minimum at the bottom, because painter y grows downward,
and an axis on the top or bottom puts its minimum at the left; `inverted`
swaps the ends. Set a y axis's side to `AxisSide::left` or
`AxisSide::right`, since `Axis` defaults to `AxisSide::bottom`. Linear, logarithmic and the
other `Scale` kinds map through the same calls. The device scale (device
pixels per logical unit) places pixel boundaries, which decimation and line
snapping need. `PlotView` and `Sparkline` draw through it; a custom plot
control uses it to place its own marks. Windows Forms charting
(`System.Windows.Forms.DataVisualization`) keeps this mapping inside
`ChartArea` and exposes it as `Axis.ValueToPixelPosition`.

Properties
----------
x
    The horizontal `ScaleMapping`, from data x to painter x.
y
    The vertical `ScaleMapping`, from data y to painter y.
plot
    The plot rectangle, in painter logical units. Marks are clipped to it
    (`clip` returns the same rectangle).
device_scale
    Device pixels per logical unit.

Methods
-------
make
    Validates and returns a `PlotTransformResult`: `check` is `valid` with
    the transform, or `plot_invalid` (an empty or non-finite rectangle, or
    a scale that is not finite and positive), `x_axis_invalid` or
    `y_axis_invalid`, with a default transform.
to_device
    The painter point of data point (`x`, `y`). A NaN coordinate stays
    NaN, and a log scale gives NaN for a value of 0 or less. Values outside
    an axis's range extrapolate past the rectangle.
y_from_device
    The data y at painter y. `x_from_device` is its horizontal counterpart.

See Also
--------
Axis : One axis's range, scale and orientation.
ScaleMapping : A validated scale prepared for mapping.
PlotViewModel : A plot's axes and interaction state, which make the transforms.

Notes
-----
`column_of` and `column_count` count device pixel columns from the plot's
left edge, for decimation (about four points per column). `map_points`
maps two equal-length arrays into caller storage and keeps NaN points as
gaps. `snap_line` moves a coordinate to the nearest device pixel center for
a stroke whose device width rounds to an odd number of pixels, and to the
nearest pixel boundary for an even one, so thin lines draw crisp.

Examples
--------
Map a data point onto a 400 by 300 plot at scale 2:

.. code-block:: cpp

   gf::plots::Axis x_axis;
   x_axis.range = gf::plots::PlotRange{0.0, 10.0};
   gf::plots::Axis y_axis;
   y_axis.range = gf::plots::PlotRange{0.0, 100.0};
   y_axis.side = gf::plots::AxisSide::left;
   const gf::plots::PlotTransformResult made =
       gf::plots::PlotTransform::make(x_axis, y_axis, gf::Rect{0.0, 0.0, 400.0, 300.0}, 2.0);
   if (made.check == gf::plots::PlotTransformCheck::valid) {
       const gf::Point point = made.transform.to_device(5.0, 50.0);   // {200, 150}
       const double value = made.transform.y_from_device(0.0);        // 100: the top
   }
