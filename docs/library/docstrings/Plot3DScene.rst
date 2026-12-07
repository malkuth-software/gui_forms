A retained 3D plot: surfaces, lines and scatters in a box, with a camera, drawn on the CPU into a premultiplied BGRA8 picture.

`Plot3DScene` keeps copies of its items, the camera, the box options and
the colors, and draws them with a deterministic visibility-buffer renderer:
one depth per pixel for surfaces, panes, grid, lines and markers alike, so
intersecting items draw correctly and the same scene gives the same pixels
on every host. `Plot3DView` keeps one and shows its picture; a program that
draws its own control can render a scene into a raster directly. Tick and
axis labels are returned with `labels` for the caller to draw as themed text.
The camera and the axis placement follow matplotlib's `mplot3d`. Windows
Forms charting has no 3D data plot (its 3D chart areas only tilt 2D series).

Work is retained from the most to the least costly: the data mesh is built
when an item, the colors or the box aspect change; the panes, grid, axis
lines and ticks are rebuilt for each render; a render draws the whole view.
Render only when the view, the size or the data changed.

Properties
----------
item_count
    The number of items in the scene.
options
    The box and decoration options (`Plot3DOptions`): box aspect (default
    4:4:3), whether panes, grid and axes show, how axis titles lie, and the
    axis titles. `set_options` throws `std::invalid_argument` for a box
    aspect that is not positive and finite; changing the aspect rebuilds the
    data mesh.
colors
    The colors the caller resolves from its theme (`Plot3DColors`): the
    three translucent panes, the grid, the axis lines, and eight series
    colors that items without a color of their own take in turn. Changing
    them rebuilds the data mesh.
mesh_build_count
    How many times the data mesh has been built since the scene was made.

Methods
-------
add_surface
    Adds a surface over a grid of at least 2 by 2 nodes (at most 4,194,304
    nodes) and returns its identity. `z` holds rows times columns heights,
    row-major, with NaN for a hole; `x` holds one value per column or per
    node, `y` one per row or per node. The surface is drawn through the
    CONV interpolant (smooth from a coarse grid), as linear cells, or flat
    shaded, colored by a colormap over z or by one color, lit by a fixed
    light, a headlight or none.
add_line
    Adds a polyline through equal-length x, y and z arrays (1 to 16,777,216
    points, each coordinate finite or NaN; a NaN breaks the line) with a
    width above 0 and at most 32 logical units. Throws
    `std::invalid_argument` otherwise, leaving the scene unchanged.
add_scatter
    Adds markers at points (same array rules as `add_line`; a point with a
    NaN is left out) with a marker shape and a size above 0 and at most 64
    logical units. Throws `std::invalid_argument` otherwise.
clear
    Removes every item. Hit tests find nothing until the next render.

See Also
--------
Plot3DView : The control that shows a 3D scene and turns, pans and zooms it.
PlotTransform : The 2D mapping from data to painter coordinates.

Notes
-----
Camera: elevation 30, azimuth -60 and roll 0 degrees by default, with a
perspective of focal length 1 (a 90 degree field of view) or an orthographic
projection, turning about a target point in box units. Zoom is held to 0.1
to 20 and focal length to 0.2 to 20. `rotate_by` turns half a turn per
picture width or height of pointer travel; `pan_by` moves the target with
the pointer; `zoom_by` keeps the point under the pointer in place.

Box: the box spans -a to a on each axis, where a is the box aspect scaled so
its largest side is 1; the data limits map onto it.

Rendering: `render` draws at a device scale of 0.5 to 8, with 1 to 4
supersamples per side, at most 8,192 device pixels per side. A failed render
returns its check (`invalid_frame`, `out_of_memory`, `build_failed`) and keeps
the previous picture and labels.

Threads: one thread, the scene's owner. A moved-from scene can only be
destroyed or assigned.
