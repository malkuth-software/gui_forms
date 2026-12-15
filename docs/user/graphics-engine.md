(graphics-engine)=
# GUI.Forms graphics engine

The GUI.Forms graphics engine (`<gui_forms/graphics/...>`) draws retained
2D and 3D scenes into a [live surface](live-surfaces.md): animated
drawings, plot marks and exhibits that change every frame without asking
the window to lay out, describe or paint again. A window's
{term}`settle <settle>` paints controls; the engine paints one control's
pixels on its own schedule.

Windows Forms leaves this to `OnPaint` and GDI+: every frame redraws the
whole picture from the application's own model, on the UI thread, with no
record of what moved. WPF keeps a retained visual tree but ties each frame
to its layout and composition passes. The engine keeps the scene, knows
what each change touched and redraws only that, into a buffer the window
shows by copying rows.

## Scenes

`GraphicsScene` holds 2D nodes: fills (`add_fill`, a `PaintPath` and a
fill rule), strokes (`add_stroke`, with width, join, miter limit and cap)
and shaded triangle meshes (`add_mesh`). Each node has a transform, a paint
(solid, linear or radial gradient, stops mixed in linear light) and a
visibility. Setters record the change; nothing is drawn until `settle`.

`settle` brings the changed nodes up to date and collects damage: the old
and new device bounds of every node whose pose, paint, path or visibility
changed, merged to at most 32 rectangles. A transform change moves the kept
outline; the path is flattened again only past a 1.5 times change of scale.
`render(target, region)` then draws the nodes that meet the region, in
order, with an exact-area coverage rasterizer (signed area per cell, 64-row
bands, nonzero or even-odd) and source-over onto an opaque background.

`GraphicsScene3D` holds meshes, spheres and tori with materials (colour,
Lambert and Blinn-Phong terms, back-face culling on by default) and an
orbit camera. It draws through `stx_raster3d`, the renderer the 3D plots
use: a binned visibility buffer with exact depth order, each pixel shaded
once, supersampled 1 to 4 times per side. 3D frames are drawn whole.

## Presenting

`GraphicsPresenter` owns the live surface. `resize(width, height)` makes or
reconfigures it (opaque, the host's native pixel format). `present(scene)`
takes a write lease, settles, and repairs the buffer it was granted:
because the pool recycles buffers, a buffer two frames old also lacks the
frames since it was shown, so the presenter keeps the damage of the last 8
frames and repairs their union with the new damage. It publishes only the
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

## Gallery

The Drawing category shows the engine: graphics-polygons,
graphics-curves (drag the control points), graphics-paths,
graphics-stress (1 to 4000 shapes with the engine's per-frame cost),
graphics-spheres, graphics-mesh (drag to orbit), graphics-surface and
chart-marks.
