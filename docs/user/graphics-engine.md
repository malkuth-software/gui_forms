(graphics-engine)=
# GUI.Forms graphics engine

Use the graphics engine to move objects or edit paths without rebuilding
a window's controls. The scene owns geometry and paint. Its presenter
updates a [live surface](live-surfaces.md) when a frame is ready. The
window retains the surface's position in the layout.

## Scenes

`GraphicsScene` holds 2D nodes: fills (`add_fill`, a `PaintPath` and a
fill rule), strokes (`add_stroke`, with width, join, miter limit and cap)
and shaded triangle meshes (`add_mesh`). Each node has a transform, a paint
(solid, linear or radial gradient, stops mixed in linear light) and a
visibility. Setters record the change; nothing is drawn until `settle`.

A single node can receive several writes between frames. `settle` processes
it once. Ordinary edits queue affected slots. A structural change
rebuilds draw order. Transforms reuse the flattened local outline until
scale changes by more than a factor of 1.5.

Damage includes the old and new bounds. Once rectangle visits cost a
whole surface, the scene can request one redraw. `render` respects the
caller's clip. Opaque, pixel-aligned rectangle interiors skip coverage
storage. Horizontal gradients on these rectangles reuse the first row.
Vertical gradients use a single colour for each row.

Other paths accumulate signed area in bands of 64 rows. Repetitions
of the same closed ring are reduced before rasterization. At a pixel
crossed by different overlapping edges, folding the average winding
can approximate the coverage. Gradient stops mix in linear light by default.

`GraphicsScene3D` retains meshes, spheres and tori. Put fixed geometry
first when constructing a scene. A pose change keeps the packed mesh
up to the first changed object and rebuilds the affected suffix. Camera
and material edits keep the geometry. Switching to a uniform material
leaves the authored vertex colours available for later use.

The 3D plots and the graphics scene use `stx_raster3d`. It bins triangles
by row bands, resolves visibility at one to four samples per axis, and
shades each distinct visible primitive once per pixel. A frame covers
the whole picture. The graphics scene delivers opaque pixels. Alpha on
the nearest surface exposes the scene background. Intersecting layers
of transparent geometry require a separate compositing pass.

## Placing ink

A paint belongs to its shape by default. To carry one continuous pattern
across two shapes, give both the same `BrushPlacement`. The transform
places one brush unit in the chosen coordinate system.

| Space | What moves with the pattern |
|---|---|
| `local` | The object, including its transform |
| `drawing` | The whole drawing under the view transform |
| `surface` | The device pixel grid |
| `stroke` | Distance along the centreline and offset along its normal |

`set_texture` copies a row-major cell of `InkSample` values. With no
palette the coverage modulates the paint. With a palette the sample
selects an ink before applying its coverage. A negative origin wraps
through the same period. `set_palette` changes only the occurrence's
inks. The cell can have up to 1024 columns and 1024 rows and a palette
of up to 256 entries.

`add_instance` gives an existing path a new identity and placement.
The source paths and texture samples are shared. The new occurrence
owns its paint, clip, pose and visibility. Editing or removing the
original leaves its instances intact. `set_clip` limits one occurrence
to the device pixels touched by a rectangle. `clear_clip` removes the limit.

## Pens, paths and picking

`set_pen_pattern` gives a stroke alternating dash and gap lengths. Use
an even count and a total period of at least half a unit. A phase moves
the starting point through the pattern. Each contour starts afresh.
The pattern continues through turns and across repair boundaries. To
trim first, use `trim_paint_path` and supply the result as the path.

A cosmetic pen measures its width, dash lengths and phase in device
pixels after transforming the centreline. An ordinary pen uses the
object's units. Up to eight ordered `PenBand` intervals can divide
the width into parallel strips. Each interval runs from 0 at the
negative normal edge to 1 at the positive edge. A gap leaves the
underlying picture visible. Band inks take precedence over the
brush colour, with texture coverage still applied.

`locate_paint_path` uses the same chord measure as `paint_path_length`.
It returns the position, unit tangent and normal, and the contour index.
At a corner the departing nonempty chord supplies the direction. At the
very end it uses the arriving chord.

After `settle`, call `pick` with a device point and an optional
tolerance in pixels. It walks visible geometry from front to back and
returns an identity and local point. It respects clips and dash gaps.
It tests the stroke envelope, including the unpainted space between
compound bands. Picking is independent of colour and opacity. A control
retains responsibility for routing input.

## Light without a geometry change

`set_edge_profile` gives a filled path or stroke a smooth edge. The
width is in device pixels, up to 128. Positive height raises the face
and negative height sinks it. Zero width removes the relief. The
renderer stores slopes in small tiles along the boundary. Change just
the height or light direction to reuse them. Small decorated shapes
also keep their coverage until a geometry change. Larger shapes can
stream coverage through the existing bands.

For a stationary 3D mesh, change the material's light direction with
`set_material`. With the STX retained-lighting backend the renderer
uses the existing sample identities, depths and interpolation weights.
A pose, visibility, culling, view, sample rate or size change requires
a new visibility pass. Older STX packages draw the same result through
the full renderer.

## Presenting

`GraphicsPresenter` owns the live surface. `resize(width, height)` makes or
reconfigures it (opaque, the host's native pixel format). `present(scene)`
takes a write lease, settles, and repairs the buffer it was granted:
because the pool recycles buffers, a buffer two frames old also lacks the
frames since it was shown, so the presenter keeps the damage of the last 8
frames. It combines repairs when a single rectangle costs no more than
the separate visits and switches to a full repair when that costs less. It publishes only the
new damage. A scene with no damage publishes nothing; a pool with no free
buffer answers `no_buffer` and the caller tries again on the next frame.

`present(GraphicsScene3D&)` and `present(GraphicsFrameSource&)` publish
whole frames. `plots::present_plot3d` presents a `Plot3DScene` this way,
flattened onto an opaque ground.

A producer on the UI thread pairs the presenter with a
`LiveSurfacePacer`: `connect_ready` posts a step after each frame shown,
the step advances the scene by the pacer's frame time and presents, and
the pacer idles when nothing moves. Nothing runs while the control is
hidden; painting the control again arms the pacer.

## Plot marks

The candlestick, radar and Sankey marks (`<gui_forms/plots/chart_marks/
chart_marks.hpp>`) are geometry: candle bodies and wicks, radar polygons
and webs, Sankey node rectangles and band outlines whose thickness carries
the flow. `PlotCandlestickSeries`, `PlotRadarSeries` and
`PlotSankeySeries` (`<gui_forms/controls/plot_series_chart_marks.hpp>`)
draw them as PlotView series with the plot's axes, pan, zoom, fit and
theme; the same geometry fills engine nodes. Dense line series stay on the
plot's decimating painter path, which already bounds their cost.

## Shared code

The shaded-triangle raster (1/16-pixel integer edges, the top-left rule,
colours interpolated in linear light) lives in Core and is shared by the
engine's meshes and the Skia executor's triangle path. The 3D scene and
`Plot3DScene` share `stx_raster3d` and one colour and picture bridge.

## GUI.Forms Graphics

In GUI.Forms Graphics, under **Drawing**, try these three comparisons.

- Drag a Bézier handle and release it. The curve stops requesting frames
  until the next edit.
- In Graphics stress, leave the population at 4,000 and move the second
  slider from 100% to 1%, then to zero. The counter reports drawing work
  averaged over one second. At zero the exhibit rests.
- Drag the shaded spheres, rotating mesh or 3D surface to orbit the
  camera. Choose **Move light only** on Rotating mesh to hold the geometry still.
  The sphere tracks and central sphere remain fixed while eight
  satellites move. The surface updates its wave five times per second,
  separately from camera motion.

Moving polygons, Paths and gradients, and the candlestick, radar and
Sankey plots show the other primitives.
