One window's memory of the theme parts the GUI.Forms theme engine has painted: a record per keyed part, with its cached raster, and the window's idle-time bakes.

Every `SurfaceRoot` owns one `EnginePartTable`. When a control paints a part
with a key (a button's face, an item's check box), the GUI.Forms theme engine
finds or makes the part's record here; the record keeps the part's last
states, its preparation, its cached raster and the paint that last drew it,
so an unchanged part composites its raster instead of drawing again. The
table also keeps the window's backplane image and the work deferred to idle
frames: animation keyframes, procedural patterns and world finish tiles,
none of which is made inside a paint. Windows Forms has no counterpart:
`VisualStyleRenderer` draws each part through `uxtheme` at every paint and
keeps nothing per part.

Bounds: records of a control's declared parts are bounded by the window's
controls and released with them. Item records (a virtualized list can paint
any number of items) are held to a cap, 4,096 for a window; beyond it the
least recently painted settled item record is evicted. Cached rasters are
held to a byte budget, evicting the least recently painted raster first, but
never one the paint in progress drew or used. Every member runs on the
window's UI thread; a table is never shared between windows.

Parameters
----------
item_record_cap
    The most item-part records kept (at least 1). A window's table uses
    `maximum_item_part_records` (4,096).

Properties
----------
item_record_count
    The live records of item parts, at most the cap except while some have
    unsettled motion.
idle_keyframes_waiting
    Whether keyframes are queued for `bake_idle_keyframe`.
patterns_waiting
    Whether procedural patterns are queued for `generate_pattern`.
finish_tiles_waiting
    Whether world finish tiles are queued for `generate_finish_tiles`.
cache_statistics
    The raster cache's counters (`RasterCacheStatistics`): rasters and
    bytes held, hits, storage reuses and allocations, uncached draws,
    evictions, bakes and slicing counts.
raster_cache_budget
    The most bytes of part rasters the table holds: 8 MiB until set.
    Setting it holds the value to 8 MiB to 96 MiB, and a budget below the
    bytes held evicts the least recently painted rasters until they fit.
    The window sets it when its size or scale changes, never during a
    paint.
window_backplane
    The window's backplane image, its region and its generation, made once
    per backplane generation, extent and scale and lent to every part that
    samples it; the image is null when none is held.

Methods
-------
acquire
    The record for a control's stable ID and a `PartKey`, made when there is
    none, with the number of item records evicted to make room. The
    overload with a `PartOwnerKey` finds a fixed part by its owner and
    interned name without building text. Allocation failure throws
    `std::bad_alloc` and leaves the table unchanged.
record
    The record a handle names, or null for a stale handle. The pointer is
    valid until the next `acquire` or release.
queue_idle_keyframe
    Keeps a copy of a raster request to bake in an idle frame, unless the
    table holds or queues it already or the queue (64 keyframes) is full.
bake_idle_keyframe
    Bakes the oldest queued keyframe the table does not hold, lending it
    the window's images, and returns whether any remain queued. A queued
    keyframe whose material images changed is dropped. A theme change
    (`invalidate_rasters`) empties the queue.
generate_pattern
    Generates the oldest queued procedural pattern (at most 32 queued) and
    holds it. A bake that asks for a pattern not held draws the fill's
    ground meanwhile; once the pattern exists, every raster that drew a
    ground is out of date, and the result says whether the waiting parts
    (`made`) or every part (`made_unrecorded`) must repaint.
finish_tile
    The world finish tile held for a key, marked used by this paint, or null
    after queueing it (at most 256 queued) and noting the part that asked,
    to repaint it when the tile exists.
generate_finish_tiles
    Paints queued finish tiles, oldest first, until one idle frame's effort
    is spent (at least one tile), and returns true when it held a tile and
    the queue is then empty, so the waiting parts repaint once for the
    whole queue. With two or more tiles, they are painted on the process's
    shared thread pool when it is free; a tile's pixels depend on its key
    alone, so the result is the same either way.
set_finish_bake_threads
    1 paints every finish tile on the window's thread; any other value lets
    the tiles go to the process's shared pool. The table owns no pool.
note_paint
    Records which theme engine inputs a part's paint read and where it was
    drawn, so that a later change to one of those inputs damages exactly
    the parts that read it. A stale handle does nothing.
note_backplane_reader
    Records whether a part's last paint sampled the window's backplane, so
    that backplane damage under it repaints it.
bake_backplane_material
    Draws the window's backplane material over a region into an image, with
    the material's image variants lent as for a part. An invalid material
    draws nothing.

See Also
--------
SurfaceRoot : The window root that owns the table.
Metrics : The window's counters, including the table's records made, released and evicted.

Notes
-----
`raster_for` returns the cached raster unchanged while its primitive,
parameters, target, states and extent are the request's; otherwise the
primitive draws again, into the cached raster's storage when the size is the
same and no recorded command still holds it. A primitive's refusal evicts
nothing and keeps the old raster.
