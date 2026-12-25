A bounded set of rectangles to repaint, merged as they are added.

A `DamageRegion` collects the areas of a window that must be repainted. Each
added rectangle is merged with any rectangle it forms an exact rectangle
with (one inside the other, or two that share a full edge), repeatedly, so
the region stays small without growing past what was damaged. It holds at
most `maximum_rectangles()` rectangles, 64 unless the program sets
`ApplicationConfig::damage_limits`; one more collapses the region to its
bounding rectangle. Windows Forms keeps the invalid region inside Win32
(`Control.Invalidate(Region)`, `WM_PAINT`'s update region) and does not show
it to the program; GUI.Forms keeps it in this type and reports its merges and
collapses in the window's `Metrics`.

Properties
----------
empty
    Whether the region holds no rectangle.
rectangles
    The rectangles, as a span valid until the region next changes. Not
    available on a temporary region.
rectangle_count
    The number of rectangles, 0 to `maximum_rectangles()`.
maximum_rectangles
    `maximum_rectangles()`, a static function: the rectangles a region keeps
    before it becomes its bounds, the process's
    `DamageLimits::region_rectangles`. `default_maximum_rectangles` (64) is
    its default, and `rectangle_ceiling` (`damage_rectangle_ceiling`, 256)
    the most it can be set to.
compaction_count
    How many merges `add` has made since the region was created. `clear`
    does not reset it.
collapse_count
    How many times the region collapsed to its bounding rectangle because one
    rectangle more than `maximum_rectangles()` was added. `clear` does not reset it.
bounds
    The smallest rectangle that holds every rectangle, or an empty rectangle
    for an empty region.
area
    The area the rectangles cover, counting overlaps once, in logical square
    units. Computed by a sweep over the rectangles' edges without
    allocating, in storage sized for `rectangle_ceiling`.

Methods
-------
add
    Adds a rectangle. An empty rectangle is ignored. The rectangle is merged
    with each held rectangle whose union with it is exactly a rectangle, and
    the merged result is tried again until no merge is left; then it is
    appended. Past `maximum_rectangles()` rectangles the region becomes its
    bounds. Allocations
    are counted under `AllocationSubsystem::damage_lists`.
clear
    Removes every rectangle. The counters keep their values.

See Also
--------
Rect : The rectangle the region holds.
Metrics : The window's counters, which record each region's merges and collapses.

Notes
-----
`DamageLimits` holds the two limits damage is kept under, for the process:
`region_rectangles` (64), this type's, and `present_rectangles` (32), the
device rectangles one present of GUI.Forms' window manager carries (the
browser, the framebuffer and Haiku) before the rest are united into their
bounds. `ApplicationConfig::damage_limits` sets them while the application is
current, and they return to the defaults when it closes; `set_damage_limits`
sets them directly and `damage_limits` reads them. Each value is clamped to 1
through `damage_rectangle_ceiling` (256): the storage that must not allocate
(the area sweep, the window manager's present) is sized for the ceiling once.
A region already holding more than a lowered limit collapses at its next
`add`.

`damage_after_scroll_copy` gives the damage a region becomes after a scroll
copy moved the pixels inside a clip: each rectangle's part inside the clip
moves with the pixels and is cut to the clip, its part outside stays where it
was, and the pixels the copy exposed are not included.

Examples
--------
Two rectangles that share an edge merge into one; a separate one stays apart:

.. code-block:: cpp

   gf::DamageRegion damage;
   damage.add(gf::Rect{0.0, 0.0, 100.0, 20.0});
   damage.add(gf::Rect{0.0, 20.0, 100.0, 20.0});   // merged: {0, 0, 100, 40}
   damage.add(gf::Rect{200.0, 0.0, 10.0, 10.0});   // kept apart
   const std::size_t count = damage.rectangle_count();   // 2
   const double area = damage.area();                    // 4100
