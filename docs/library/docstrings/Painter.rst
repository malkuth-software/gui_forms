The drawing interface a control paints through: transforms, clips, fills, strokes, gradients, shadows, text, images, part rasters, live surfaces and patterns, in logical units.

A control's `on_paint` receives a `Painter` and draws with it in logical
units; the painter maps them to device pixels at the window's scale. The
same calls reach every painter: the recording painter, which keeps a
retained display list for the frame; the Skia raster painter, which draws
pixels; and minimal painters such as the headless host's. A derived painter
must implement the pure members (`save`, `restore`, `translate`,
`clip_rect`, `fill_rect`, `stroke_rect`, `draw_line`, `draw_text_utf8`,
`draw_image`); every other member has a base implementation built from
those, coherent but approximate (gradients in bands, shadows in rings,
rounded shapes in slices), which the recording and Skia painters replace
with exact drawing. The counterpart in Windows Forms is
`System.Drawing.Graphics` in `OnPaint`. In a window, the painter a control
receives records its calls into a retained display list, which the window
replays for later frames until the control is invalidated.

State nests: `save` and `restore` pair, and so do `begin_group` with
`end_group` and `begin_transform` with `end_transform`; each pair ends in
the scope it began in. Invalid input (an empty or non-finite rectangle,
invalid gradient stops, an invalid path or style) draws nothing rather than
throwing.

Methods
-------
save
    Saves the transform and clip; `restore` returns to them. Counterpart of
    `Graphics.Save`.
restore
    Returns to the transform and clip of the matching `save`. Counterpart
    of `Graphics.Restore`.
translate
    Moves the origin by `offset` logical units. Counterpart of
    `Graphics.TranslateTransform`.
clip_rect
    Narrows the clip to its intersection with `rect` until the matching
    `restore`. Counterpart of `Graphics.IntersectClip`.
fill_rect
    Fills `rect` with `color`. Counterpart of `Graphics.FillRectangle`.
fill_rounded_rect
    Fills `rect` with its corners rounded by `radius` (held to half the
    shorter side). The base implementation fills it in horizontal slices.
stroke_rect
    Strokes the outline of `rect`, `width` logical units wide. Counterpart of
    `Graphics.DrawRectangle`.
stroke_rounded_rect
    Strokes a rounded rectangle's outline. The base implementation strokes a
    square-cornered rectangle.
stroke_rounded_rect_corners
    Strokes a rectangle with each corner rounded by its own radius. The base
    implementation strokes with the largest of the four radii.
fill_rounded_rect_corners
    Fills a rectangle with each corner rounded by its own radius. The base
    implementation fills under `clip_rounded_rect_corners`.
clip_rounded_rect_corners
    Narrows the clip to `rect` with each corner rounded by its own radius.
    The base implementation rounds every corner by the largest of the four,
    so it never shows more than the exact clip at a corner.
fill_linear_gradient
    Fills `rect` with stops laid along the line from `start` to `end`,
    padded beyond its ends. Counterpart of a `LinearGradientBrush`. The base
    implementation fills 48 bands along the dominant axis.
fill_linear_gradient_spread
    As `fill_linear_gradient`, with `spread` beyond the ends: `pad`,
    `repeat` or `reflect`. The base implementation pads.
fill_radial_gradient
    Fills `rect` with stops laid from `center` (offset 0) to the ellipse of
    `radii` (offset 1), padded beyond it. Counterpart of a
    `PathGradientBrush` over an ellipse. Radii that are not positive draw
    nothing; the base implementation fills 40 rings under a clip to `rect`.
fill_conic_gradient
    Fills `rect` with stops laid by angle about `center`, clockwise from
    `start_degrees` (0 along +x), one turn from offset 0 to 1: a hue wheel.
    The base implementation fills 90 wedges.
fill_checker
    Fills `rect` with a checkerboard. Cells narrower than one unit, or more
    than `maximum_checker_cells` cells, fill the rectangle with the average
    of the two colors.
fill_grid_pattern
    Draws the lines of a grid pattern that cross `rect`, clipped to it.
fill_path
    Fills a curved path (`PaintPathView`) by `rule`, every contour, open ones
    closed by a straight segment. Counterpart of `Graphics.FillPath`. The base
    implementation flattens the path into at most 2,048 points and 64
    contours and fills by scan rows.
stroke_path
    Strokes a curved path with a `StrokeStyle`'s width, joins, caps, dashes
    and trim. Counterpart of `Graphics.DrawPath`.
stroke_polyline
    Strokes an open polyline through a caller-owned span of points as one
    command; a NaN point breaks the line. The painter reads the span during
    the call only and allocates nothing per point.
stroke_shared_path
    Strokes a `SharedPaintPath`; a recording keeps the shared owner instead
    of copying the path. The base implementation calls `stroke_path`.
clip_shared_path
    Narrows the clip to a `SharedPaintPath`'s interior. The base
    implementation calls `clip_path`.
draw_line
    Draws a straight line from `from` to `to`, `width` logical units wide.
    Counterpart of `Graphics.DrawLine`.
draw_text_utf8
    Draws one line of UTF-8 text with its baseline starting at `origin`, in
    `font` and `color`, shaped with the same metrics `measure_text_utf8`
    reports. Counterpart of `TextRenderer.DrawText`.
draw_text_runs
    Draws many runs in one font in one call, each as `draw_text_utf8` would
    draw it; a renderer may share the font's setup across them.
draw_rotated_text_utf8
    Draws one line of text turned `degrees` about `anchor`; 0 draws the same
    pixels as `draw_text_utf8`.
draw_image
    Draws a registered image stretched over `destination`, at `opacity`
    (default 1). Below 1x on either axis the raster painter draws a copy
    resampled by pixel area to the device size; at or above 1x it filters
    linearly. Counterpart of `Graphics.DrawImage`.
draw_image_region
    Draws the `source` rectangle of an image, in source pixels, over
    `destination`: the primitive behind image strips, texture fills and
    nine-patch materials. The base implementation draws the whole image.
draw_image_region_sampled
    As `draw_image_region`, with the sampling chosen (`ImageSampling`, such
    as nearest neighbor for pixel art). The base implementation ignores the
    sampling.
fill_image_pattern
    Fills `destination` with an image repeated at `logical_tile_size`, the
    first tile at its top-left corner, as one command whatever the count;
    `wrap` chooses tiling, mirroring or clamping the edges. Counterpart of a
    `TextureBrush`. The base implementation draws at most 4,096 tiles (one
    stretched image beyond that) and draws `mirror` as `tile`.
draw_live_surface
    Draws the newest complete frame of a `LiveSurface` over `destination`;
    its producer may publish from another thread. The base implementation
    draws nothing; the window's renderer draws the surface.
draw_part_raster
    Composites one of the GUI.Forms theme engine's part rasters with its
    top-left corner at `origin`, one raster pixel per device pixel on the
    nearest device pixel, so the part is never resampled. A raster made for
    another display scale, or a null raster, draws nothing; so does the
    base implementation.
draw_part_raster_scaled
    Composites a part raster stretched over `destination`, sampled
    bilinearly through the same blend on every host: how the engine shows a
    part while its presentational scale moves. The base implementation
    draws nothing.
draw_surface_material
    Draws a `SurfaceMaterial` over `bounds`. Painters that composite part
    rasters bake it with the theme engine's material kernel, so a material
    looks the same as a control's face or in a control's own paint. The
    base implementation draws its layers as fills, strokes and shadows.
draw_prepared_text
    Draws a `PreparedTextLayout` at `baseline` when it still matches the
    expected layout authority; a recording keeps its immutable storage.
end_group
    Ends the paint group begun by the matching `begin_group` and composites
    it with its opacity, composite mode and effect. The base implementation
    restores.
end_transform
    Ends the transform group begun by the matching `begin_transform`.
fill_retained_radial_gradient
    The replay of a recorded radial gradient fill; a painter may keep the
    gradient's prepared form in the command's cache. The default draws as
    `fill_radial_gradient` (pad) or `fill_radial_gradient_spread`.
draw_retained_part_raster_scaled
    The replay of a recorded `draw_part_raster_scaled`; a painter may keep
    the resampled image in the command's cache. The default draws as
    `draw_part_raster_scaled`.

See Also
--------
Control : Paints through a painter in `on_paint`.
PaintPath : A curved path built verb by verb.
PaintFramebuffer : An offscreen target with its own painter.
SurfaceMaterial : A layered material a painter draws as one.

Notes
-----
Paint groups nest at most 4 deep (`maximum_paint_group_depth`); a group
begun deeper draws without isolation and is counted as a refusal in the
window's `Metrics`. Inside a transform group that does more than translate,
text is shaped as outside and its glyph outlines are rasterized under the
map.

Batched calls (`stroke_polyline`, `fill_rects`, `fill_rects_each`,
`stroke_segments`, `draw_markers`, `fill_band`) draw a whole caller-owned
span as one command, read during the call only.
