A bounded set of rectangles to repaint, merged as they are added.

A `DamageRegion` collects the areas of a window that must be repainted. Each
added rectangle is merged with any rectangle it forms an exact rectangle
with (one inside the other, or two that share a full edge), repeatedly, so
the region stays small without growing past what was damaged. It holds at
most `maximum_rectangles` (64) rectangles; one more collapses the region to
its bounding rectangle. Windows Forms keeps the invalid region inside Win32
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
    The number of rectangles, 0 to 64.
compaction_count
    How many merges `add` has made since the region was created. `clear`
    does not reset it.
collapse_count
    How many times the region collapsed to its bounding rectangle because a
    65th rectangle was added. `clear` does not reset it.
bounds
    The smallest rectangle that holds every rectangle, or an empty rectangle
    for an empty region.
area
    The area the rectangles cover, counting overlaps once, in logical square
    units. Computed by a sweep over the rectangles' edges without
    allocating.

Methods
-------
add
    Adds a rectangle. An empty rectangle is ignored. The rectangle is merged
    with each held rectangle whose union with it is exactly a rectangle, and
    the merged result is tried again until no merge is left; then it is
    appended. Past 64 rectangles the region becomes its bounds. Allocations
    are counted under `AllocationSubsystem::damage_lists`.
clear
    Removes every rectangle. The counters keep their values.

See Also
--------
Rect : The rectangle the region holds.
Metrics : The window's counters, which record each region's merges and collapses.

Notes
-----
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
