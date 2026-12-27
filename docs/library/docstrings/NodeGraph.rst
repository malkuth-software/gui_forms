The model a `NodeCanvas` draws and edits: nodes with ports, links from outputs to inputs, an undo log and a text document format.

Nodes, their ports and the links between ports are records in the graph's
slot arrays, never child controls: a `NodeCanvas` paints and hit-tests them.
Geometry is in world units (`WorldPoint`, `WorldRect`, 64-bit floating
point, so deep zoom keeps placement); a node's coordinates and size are
bounded by 2^24 (`maximum_graph_coordinate`). The graph is owned by the
application and borrowed by the canvases that show it, on one thread, the
application's UI thread. It is not copyable. Windows Forms has no
counterpart.

Identities (`NodeId`, `LinkId`) carry a generation. Removing a record frees
its slot for reuse with a newer generation, so an identity kept past its
record's removal is stale, and every operation refuses it with
`GraphStatus::stale_identity`; nothing dereferences a stale identity. Each
operation validates every argument before it changes anything, so a refused
operation leaves the graph as it was, and each successful one advances
`revision`, which the canvas and the link router read to know their caches
are stale. Port lamps are evaluation state: `set_port_lamp` advances
`lamp_revision` instead, and is neither recorded for undo nor saved.

Properties
----------
node_count
    The number of live nodes.
link_count
    The number of live links.
node_slots
    Every node slot, live or free, in slot order, which is the order the
    canvas paints and the router routes in. A slot's identity is
    ``{index, record.generation}``; a free slot has `live` false and stale
    fields. Borrowed until the next operation.
link_slots
    Every link slot, as `node_slots`.
revision
    Advances on every successful operation except `set_port_lamp`, and on
    undo, redo, load and a rollback that reverted something; never zero and
    never back to an older number.
lamp_revision
    Advances on every `set_port_lamp` that changes a lamp; never zero.
    Lamps also change with the structure (a load turns every lamp off, an
    undo can bring back a node with its lamps), so a painter of lamps
    watches both counters.
undo_limits
    The undo log's bound (`UndoLimits`): at most 10,000 steps and 64 MiB by
    default. When a new step passes either limit the oldest steps are
    dropped, except the newest, which always stays. `maximum_steps` 0 turns
    recording off and empties the log. `set_undo_limits` discards the redo
    steps, applies the new bound at once, also while a group is open, and
    reserves the step table.
undo_steps
    The number of steps `undo` can revert.
redo_steps
    The number of reverted steps `redo` can reapply. Recording any new
    operation discards them.
undo_bytes
    The log's size estimate in bytes: each record's fixed size plus the
    texts, ports and positions it keeps. `undo_limits` bounds it.
formed_steps
    The steps formed since the graph was made, less those a rollback took
    back. The bound dropping old steps, `undo`, `redo`, `clear_undo` and
    `load` leave it as it is, so a consumer that keeps a list of its own
    beside the log reads from it how many steps a change formed, and from
    `undo_steps` how many the bound dropped.

Methods
-------
reserve
    `reserve(nodes, links)` reserves slot storage so that loading that many
    nodes and links reallocates nothing.
add_node
    `add_node(spec)` adds a node from a `NodeSpec`: its stable text key
    (unique among live nodes, 1 to 64 bytes of ASCII letters, digits, `_`,
    `.` and `-`), its kind, title, bounds, ports (at most 256) and
    properties (at most 256). Returns the new `NodeId`, or a refusal:
    `duplicate_key` for a key a live node has; `invalid_argument` for a
    malformed key, bounds, port or property name, a repeated property
    name, or a text over 65,536 bytes; `capacity` for too many ports or
    properties. Like every recorded operation, it may throw `std::bad_alloc`
    while it makes room in the undo log, after validation and before any
    change; the graph is then unchanged, though the redo steps may be gone.
remove_node
    Removes a node and every link to or from it, as one undo step.
move_nodes
    `move_nodes(nodes, delta)` moves every listed node by a world distance.
    One stale identity, or a node that would pass the coordinate bound,
    refuses the whole move; a node listed twice moves once. Inside an undo
    group, a move of the same nodes in the same order as the group's
    previous record joins that record, so a drag records once and allocates
    nothing after its first frame.
set_node_bounds
    Gives a node new bounds (a resize or a placement). Coordinates and size
    must be within the bound and the size nonnegative.
set_title
    `set_title(node, title)` replaces a node's title, at most 65,536 bytes,
    as one undo step.
set_property
    `set_property(node, name, value)` sets a named property's text: in
    place when the node has it, else appended after its other properties.
    The graph keeps properties as text and never interprets them. A name is
    1 to 64 bytes of ASCII letters, digits, `_`, `.` and `-`, starts with a
    letter, and is none of the document's field words (`kind`, `title`,
    `bounds`, `port`).
remove_property
    `remove_property(node, name)` removes a named property as one undo step;
    `GraphStatus::missing_property` when the node has none of that name.
set_port_lamp
    `set_port_lamp(port, lamp)` shows a port's status lamp: off, on or
    error. It advances `lamp_revision`, not `revision`, and is not recorded
    or saved; writing the lamp a port already shows changes nothing.
connect
    `connect(from, to)` links an output to an input of another node that
    has no link yet, naming the link ``l.<n>`` from a counter that only
    increases, so no automatic ID is handed out twice in the graph's life.
    `connect(from, to, key)` takes the caller's link ID instead, under the
    node key rules. Refusals: `wrong_direction`, `occupied`, `same_node`,
    `bad_port`, `duplicate_key`. Returns the new `LinkId`.
disconnect
    Removes a link as one undo step. The link's ID is kept, so undo or redo
    reattaches it under the same ID.
undo
    Reverts the newest applied step, restoring exact state: the same slots,
    generations, free lists and bytes, so an identity that undo made stale
    is live again after redo. Advances the revision once and never
    allocates. `nothing_to_undo` with no step; `group_open` while an undo
    group is open.
redo
    Reapplies the oldest reverted step, as `undo` reverts one;
    `nothing_to_redo` with none and `group_open` while a group is open.
begin_undo_group
    Opens an undo group. Groups nest; every operation between the outermost
    begin and its end forms one step (one gesture, one edit), and an empty
    group forms none.
end_undo_group
    Closes one level of the open group; closing the outermost level ends
    the step, and only then does the log's bound drop its oldest steps.
    `GraphStatus::no_group` when no group is open.
rollback_undo_group
    Cancels the open group, as Escape during a drag does: reverts every
    operation recorded since the outermost begin, newest first and exactly
    as undo does, removes the group's step, and closes every level. The
    oldest steps are as they were before the group began. Lamp
    writes inside the group stay. `no_group` without an open group;
    `nothing_to_undo` when recording is off, the group then closed with its
    operations kept. Never allocates.
clear_undo
    Drops every step; `group_open` while a group is open.
save
    `save(storage)` writes the document into a character span and returns
    the bytes written and the document's size. Storage shorter than the
    document is refused with `GraphSaveStatus::storage_too_small` and left
    untouched, so a call with empty storage measures. Never allocates.
load
    `load(document)` replaces the graph's contents with a document's. The
    whole document is read and checked first; only then is the graph
    changed, with nothing left that can fail. A refusal leaves the graph and
    its undo log as they were and names the `GraphLoadError` and its byte
    offset, line and column. Nodes take slots 0, 1, ... in document order
    with newer generations, so no identity from before the load is live
    after it; the undo log is emptied and the revision advances once.
    Refused with `undo_group_open` while a group is open. May throw
    `std::bad_alloc` while building its work storage, before any change.
node
    The record of a live node, or null for a stale identity. Borrowed until
    the next operation.
link
    The record of a live link (`LinkRecord`: its ID and its two ends), or
    null for a stale identity. Borrowed until the next operation.
port
    The record of one port of a live node (`PortRecord`: name, direction,
    side, offset, lamp and socket type), or null for a stale node or a port
    index beyond its ports. Borrowed until the next operation.
property
    A node's named property, or null.
find_node
    The live node with a key, or a stale identity; O(log n).
find_link
    The live link with an ID, or a stale identity; O(log n).
link_into
    The link into an input, or a stale identity when it has none.

See Also
--------
NodeCanvas : The control that draws the graph and turns input into its operations.
LinkRouter : The obstacle-avoiding routes of the canvas's routed link style.

Notes
-----
The document format, version 1, as `save` writes it: ASCII outside quoted
texts, one statement or field per line, every line ending in ``\n``, fields
indented four spaces. Nodes come in slot order, then links in slot order,
then ``end;``, which makes every truncation detectable. A node lists kind,
title, bounds (x, y, width, height), its ports in order (direction, side,
offset, socket type, name), then its properties. A link names its ends as
``<node key>:<port index>``. Numbers are the shortest decimal that reads
back to the same double. Texts are quoted, with the escapes ``\\``, ``\"``,
``\n``, ``\t``, ``\r`` and ``\xHH``.

`load` also accepts spaces and tabs between tokens, blank lines, ``#``
comments, CRLF line ends, no line end after ``end;``, any
``std::from_chars`` spelling of a number and ``\xHH`` in either case; the
next save writes the canonical form. For every document `save` wrote, load
then save reproduces it byte for byte, and undoing every operation since a
load saves the loaded document's bytes. A node line ``<name>: "<text>";``
whose name is not a field word is read as a property and written back, so
quoted fields of a later version survive an edit. Any other unknown line is
refused with its position. A document holds at most 1,048,576 nodes and
4,194,304 links.

No walk of the graph recurses: every walk is a loop over the slot arrays.

Examples
--------
Build two nodes, link them, and undo the link:

.. code-block:: cpp

   gf::NodeGraph graph;
   gf::NodeSpec noise;
   noise.key = "noise";
   noise.kind = "noise_texture";
   noise.title = "Noise";
   noise.bounds = gf::WorldRect{120.0, 40.0, 100.0, 60.0};
   noise.ports.push_back(gf::PortRecord{.name = "color", .direction = gf::PortDirection::output,
                                        .side = gf::PortSide::right, .socket_type = 3U});
   gf::NodeSpec mix;
   mix.key = "mix";
   mix.kind = "mix_color";
   mix.title = "Mix";
   mix.bounds = gf::WorldRect{360.0, 60.0, 100.0, 60.0};
   mix.ports.push_back(gf::PortRecord{.name = "a", .direction = gf::PortDirection::input,
                                      .side = gf::PortSide::left, .socket_type = 3U});
   const gf::GraphResult from = graph.add_node(noise);
   const gf::GraphResult to = graph.add_node(mix);
   const gf::GraphResult link =
       graph.connect(gf::PortRef{from.node, gf::PortIndex{0U}}, gf::PortRef{to.node, gf::PortIndex{0U}});
   if (link.status != gf::GraphStatus::ok) return;
   const gf::GraphResult undone = graph.undo();   // graph.link_count() is now 0
   if (undone.status != gf::GraphStatus::ok) return;

Save the document, measuring first:

.. code-block:: cpp

   gf::NodeGraph graph;
   const gf::GraphSaveResult measured = graph.save(std::span<char>());
   std::vector<char> storage(measured.required);
   const gf::GraphSaveResult saved = graph.save(std::span<char>(storage.data(), storage.size()));
   if (saved.status != gf::GraphSaveStatus::ok) return;
   const std::string document(storage.data(), saved.written);   // "gui-forms-graph 1;\nend;\n"
