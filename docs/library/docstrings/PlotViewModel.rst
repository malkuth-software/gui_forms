The view and gesture state of a plot: its axes and their visible ranges, the plot rectangle, the gesture in progress and the query selection.

`PlotViewModel` holds no renderer and no control, so it runs and is tested
without a window. `PlotView` keeps one and forwards its pointer, wheel and
key input to it; each input returns a `PlotViewChange` that says whether the
view (some axis's range), the selection or only a transient (the dragged
box) changed, so the control repaints and raises its change event once per
change. `PlotView::view_model` reads it. Windows Forms charting
(`System.Windows.Forms.DataVisualization`) puts zoom and scroll on each
`Axis.ScaleView` and the cursor selection on `ChartArea.CursorX` and
`CursorY`; here one model owns all of it.

The default bindings, pointer first, then the keyboard alternative:

- **Pan**: left drag in the plot, or on an axis to pan that axis only;
  the arrow keys, a page at a time with Shift.
- **Zoom**: the wheel about the pointer, or on an axis to zoom that axis
  only; ``+`` and ``-``, or Ctrl with the arrow keys per axis.
- **Box zoom**: right drag, or Ctrl+left drag (`set_box_zoom_binding`).
- **Fit**: double click; Home.
- **Query**: Ctrl+right drag, kept as the selection; the selection's
  handles.
- **Follow**: End resumes following the newest data.

Properties
----------
gesture_axes : default ``PlotGestureAxes::both``
    Which orientations input may move. With `x_only` or `y_only`, every
    pointer gesture, box zoom, key and fit moves only that orientation's
    axes; the others change only through `set_x_range` and `set_y_range`.
    An unknown value counts as `both`.
x_axes
    The horizontal axes, at most four; the first is the primary axis. Set
    with `set_axes`.
y_axes
    The vertical axes, at most four; the first is the primary axis.
plot : default ``Rect{}``
    The plot rectangle in logical units, which pointer positions and the
    keys' page sizes are measured against.
gesture
    The gesture in progress: `none`, `pan`, `box_zoom` or `query`.
selection
    The query selection, a rectangle in data units of the primary axes, or
    none.

Methods
-------
set_box_zoom_binding
    Chooses the box zoom's pointer binding: right drag (the default, with
    Ctrl+right drag as query) or Ctrl+left drag (with Ctrl+right drag as
    query).
set_y_range
    Sets vertical axis `index`'s range directly. Returns false, changing
    nothing, for an index past the axes, a range the axis cannot take (not
    finite and increasing, not positive on a log axis, or too narrow for
    its magnitude), the current range, or a range that moves a locked end.
    `set_x_range` is its horizontal counterpart.
clear_selection
    Removes the query selection.
pointer_moved
    Moves the gesture in progress. Movement under 3 logical units from the
    press is ignored, so a click is not a drag. A pan moves the axes by the
    travel since the last move; a box zoom or query only updates the box.
pointer_released
    Ends the gesture. A box zoom sets the admitted axes to the box's data
    ranges and stops their following; a query sets the selection. A gesture
    that never passed the drag threshold changes nothing.
key
    Applies a navigation key. Left and right pan the x axes by a tenth of
    the plot's width (a whole width with Shift), up and down the y axes;
    with Ctrl they zoom those axes by 1.25 about the center. `zoom_in` and
    `zoom_out` zoom every axis by 1.25. Home fits to `bounds`; End makes
    every follow-tail x axis follow again.

See Also
--------
PlotView : The control that draws a plot and feeds its input to this model.
PlotTransform : Maps data to painter coordinates for the model's axes.
Axis : One axis's range, scale, lock and follow settings.

Notes
-----
Locks: a locked end never moves. A pan moves both ends, so an axis with
either end locked refuses it. A zoom with one end locked zooms about that
end; with both locked it is refused.

Following: an x axis whose `follow.tail` is set keeps its maximum on the
newest data (`follow_tail`) until the user pans or zooms it; it then stays
put until a fit or End.

Zones: a gesture that starts in the plot moves every admitted axis; one that
starts over an axis moves that axis alone, by the drag's travel along it or
about the wheel's position along it.

Step sizes: a wheel notch zooms by 1.1 (fractions of a notch scale
linearly); a fit leaves 2 % padding on each side.

Examples
--------
Pan a plot one tenth to the right with the keyboard:

.. code-block:: cpp

   gf::plots::Axis x_axis;
   x_axis.range = gf::plots::PlotRange{0.0, 100.0};
   gf::plots::Axis y_axis;
   y_axis.side = gf::plots::AxisSide::left;
   const gf::plots::Axis xs[] = {x_axis};
   const gf::plots::Axis ys[] = {y_axis};

   gf::plots::PlotViewModel model;
   model.set_axes(xs, ys);
   model.set_plot(gf::Rect{0.0, 0.0, 400.0, 300.0});
   const gf::plots::PlotViewChange change =
       model.key(gf::plots::PlotKey::right, gf::plots::PlotModifiers{}, gf::plots::PlotDataBounds{});
   // change.view is true; x_axes()[0].range is about {10, 110}
