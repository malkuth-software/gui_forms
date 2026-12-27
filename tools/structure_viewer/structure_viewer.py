#!/usr/bin/env python3
"""Packs the audit's symbol graph for the structure viewer.

The structure viewer draws GUI.Forms, stx and STXlib as layers of areas,
lowest first, with every area openable down to its classes and functions
and every reference between them traceable. This script turns the audit's
export (audit_export.py beside it) into the viewer's two data files; the
viewer (viewer.js beside it) lays the graph out in the browser.

  python3 -B tools/structure_viewer/structure_viewer.py --export export.json.gz
      --gui-forms . --stx ../stx --stxlib ../stxlib
      [--docs DOCS_DIRECTORY] [--output DIRECTORY] [--code DIRECTORY]

--docs writes into DOCS_DIRECTORY/_static/structure/, --output into
DIRECTORY; each gets the same four files, none of which makes a network
request beyond its own folder:
- viewer.js: the viewer. It mounts into the element with the id sv-app and
  loads the two data files from beside itself.
- structure-summary.js: what the first view needs (bands, areas, the
  children each closed card previews, the references between them).
- structure-symbols.js: the whole graph.
- index.html: the viewer as a page of its own.
--code writes each symbol's source file, read from git at the snapshot's
commits, under DIRECTORY/<repository>/<path>; a host that passes that
folder to the viewer (data-code-base on the mount element) shows code.

Inputs: the export records the gui_forms commit the audit read; the layer
manifest (manifests/layers.toml), the control registry
(manifests/controls.json) and stx.lock are read from git at that commit,
and stx's stxlib.lock at the stx commit, so no checkout is changed.
core_layers.json beside this script groups core's unranked areas by the
layer each serves. Each run adds the snapshot's against-rank summary to
snapshots/ beside this script; the summary file carries all of them, so the
viewer can compare with an earlier snapshot.

What the export does here and the browser does not (DOCS_DESIGN.md in the
viewer's working folder gives the reasons):
- Bands and rows: each area is placed in the layer the manifest gives it;
  control areas are grouped into families by the category most of their
  controls have; core's unranked areas by core_layers.json.
- Name groups: the members of a class with more than 40 are grouped by the
  component that defines them, an area's loose functions and values by
  namespace, and a list of more than 40 names by shared leading words.
- Order: nodes are numbered depth first from the bands, children in the
  export's order (component, file, line), so each area's symbols are
  contiguous, neighbours share files and references stay short. The viewer
  sorts children by symbol count itself.

The data files hold one container each: the bytes GFSV, a format byte, then
sections (name length and name, payload length, payload; lengths as
unsigned LEB128 varints), the whole compressed with gzip and given to the
viewer as base64 in a script. viewer.js's decode() names every section.
"""
from __future__ import annotations

import argparse
import base64
import gzip
import json
from pathlib import Path
import re
import subprocess
import sys

TOOL_DIRECTORY: Path = Path(__file__).resolve().parent
VIEWER_TEMPLATE: str = 'viewer.js'
PAGE_TEMPLATE: str = 'page.html'
CORE_LAYERS: str = 'core_layers.json'
SNAPSHOT_DIRECTORY: Path = TOOL_DIRECTORY / 'snapshots'
DOCS_SUBDIRECTORY: str = '_static/structure'
SUMMARY_FILE: str = 'structure-summary.js'
SYMBOLS_FILE: str = 'structure-symbols.js'
EXPORT_FORMAT: int = 3
CONTAINER_MAGIC: bytes = b'GFSV'
CONTAINER_FORMAT: int = 1
GITHUB_ADDRESS: str = 'https://github.com/malkuth-software/gui_forms'

# Columns of an export node row.
KIND, NAME, PARENT, FILE, LINE0, LINE1, FLAGS, COMPONENT, NAMESPACE = range(9)

CLASS_KINDS: frozenset[str] = frozenset(('class', 'struct', 'union', 'objc-class'))
CARD_KINDS: frozenset[str] = frozenset(('module', 'family'))
EDGE_KIND_NAMES: dict[str, str] = {
    '1': 'call', '2': 'type', '4': 'ref', '8': 'base', '16': 'override', '32': 'friend'}
COUNT_SHIFT: int = 6
KIND_MASK: int = 63

# Name groups (formerly made in the browser at load time).
GROUP_MEMBER_LIMIT: int = 40
GROUP_LOOSE_LIMIT: int = 12
GROUP_SHARED_MINIMUM: int = 3
GROUP_SHARE_LIMIT: float = 0.6
GROUP_WORD_STEPS: int = 3
# A closed card previews this many of its children; an area with fewer
# symbols than COMPACT_LEAVES shows no preview (viewer.js has the same).
PREVIEW_CHILDREN: int = 10
COMPACT_LEAVES: int = 100


# Git ---------------------------------------------------------------------------

def git(repository: Path, arguments: list[str], payload: bytes | None = None) -> bytes:
    completed: subprocess.CompletedProcess[bytes] = subprocess.run(
        ['git', '-C', str(repository)] + arguments, input=payload,
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=False)
    if completed.returncode != 0:
        message: str = completed.stderr.decode('utf-8', 'replace').strip()
        raise RuntimeError('git ' + ' '.join(arguments[:2]) + ' in ' + str(repository) + ': ' + message)
    return completed.stdout


def lock_commit(text: str) -> str:
    match: re.Match[str] | None = re.search(r'^\s*commit\s*=\s*"([0-9a-f]{40})"', text, re.MULTILINE)
    if match is None:
        raise RuntimeError('lock file has no commit line')
    return match.group(1)


# The layer manifest ---------------------------------------------------------

def toml_list(text: str, key: str) -> list[str]:
    match: re.Match[str] | None = re.search(r'^' + key + r'\s*=\s*\[(.*?)\]', text, re.DOTALL | re.MULTILINE)
    if match is None:
        raise RuntimeError('layers.toml has no ' + key)
    return re.findall(r'"([^"]+)"', match.group(1))


def manifest_exceptions(text: str) -> list[dict[str, object]]:
    exceptions: list[dict[str, object]] = []
    for block in text.split('[[exception]]')[1:]:
        def field(name: str) -> str:
            match: re.Match[str] | None = re.search(r'^' + name + r'\s*=\s*"([^"]*)"', block, re.MULTILINE)
            return match.group(1) if match else ''
        names: re.Match[str] | None = re.search(r'^names\s*=\s*\[(.*?)\]', block, re.DOTALL | re.MULTILINE)
        exceptions.append({
            'id': field('id'), 'from': field('from'), 'to': field('to'), 'reason': field('reason'),
            'names': re.findall(r'"([^"]+)"', names.group(1)) if names else []})
    return exceptions


# The tree --------------------------------------------------------------------

class Graph:
    """The export's rows, grown by families and groups, with the viewer's
    extra tables keyed by row."""

    def __init__(self, export: dict[str, object]) -> None:
        self.strings: list[str] = export['strings']  # type: ignore[assignment]
        self.files: list[str] = export['files']  # type: ignore[assignment]
        self.nodes: list[list] = export['nodes']  # type: ignore[assignment]
        self.adjacency: list = export['adj']  # type: ignore[assignment]
        self.counts: dict[str, int] = export['counts']  # type: ignore[assignment]
        self.empty: int = self.strings.index('')
        self.notes: dict[int, str] = {}
        self.about: dict[int, str] = {}
        self.purposes: dict[int, str] = {}

    def add(self, kind: str, name: str, parent: int, component: int, namespace: int) -> int:
        self.nodes.append([kind, name, parent, -1, 0, 0, 0, component, namespace])
        self.adjacency.append(0)
        return len(self.nodes) - 1


def top_ancestor(graph: Graph, number: int, cache: dict[int, int]) -> int:
    chain: list[int] = []
    while number not in cache and graph.nodes[number][PARENT] >= 0:
        chain.append(number)
        number = graph.nodes[number][PARENT]
    top: int = cache.setdefault(number, number)
    for link in chain:
        cache[link] = top
    return top


def place_bands(graph: Graph, manifest: str) -> tuple[list[dict[str, object]], list[str], dict[str, dict]]:
    """Bands lowest first; each holds rows of module rows."""
    layers: list[str] = toml_list(manifest, 'layers')
    core_order: list[str] = toml_list(manifest, 'core_order')
    bands: list[dict[str, object]] = [
        {'id': 'stxlib', 'title': 'STXlib', 'note': 'standard library replacement; names nothing above'},
        {'id': 'stx', 'title': 'stx', 'note': 'packages built on STXlib'}]
    for layer in layers:
        if layer == 'automation':
            continue  # src/runtime/automation is not a module of its own in the audit; it sits in runtime
        bands.append({'id': layer, 'title': layer, 'note': ''})
    bands.append({'id': 'programs', 'title': 'programs',
                  'note': 'Gallery, demos, examples, lab, tools, generated sources'})
    for band in bands:
        band['rows'] = []
    by_id: dict[str, dict] = {str(band['id']): band for band in bands}
    by_id['core']['note'] = ('nine areas ranked, lowest first; the others, and public header areas with no '
                             'source area, are not ranked against each other')
    by_id['runtime']['note'] = 'holds automation (src/runtime/automation), a layer of its own in the manifest'
    by_id['core']['rows'] = [{'title': 'ranked, lowest first', 'ranked': True, 'modules': []},
                             {'title': 'not ranked against each other', 'modules': []}]
    header_layer: dict[str, str] = {}
    for match in re.finditer(r'^"include/gui_forms/([a-z_]+)/"\s*=\s*"([a-z_]+)"', manifest, re.MULTILINE):
        header_layer[match.group(1)] = match.group(2)

    def place(module: str) -> tuple[str, int]:
        parts: list[str] = module.split('/')
        if parts[0] in ('stxlib', 'stx'):
            return parts[0], 0
        layer: str = parts[1]
        area: str = parts[2] if len(parts) > 2 else ''
        if layer == 'core':
            if area in ('threading', 'drawing'):
                return area, 0
            return 'core', 0 if area in core_order else 1
        if layer == 'api':
            # A public header area with no source area of its own: the manifest's [paths] table
            # names its layer, and core holds whatever the table does not name.
            named: str = header_layer.get(area, 'core')
            return named, 1 if named == 'core' else 0
        if layer == 'platform':
            return 'core', 1  # src/platform is compiled into core
        if layer in by_id:
            return layer, 0
        return 'programs', 0

    for number, node in enumerate(graph.nodes):
        if node[KIND] != 'module':
            continue
        band_id, row_number = place(node[NAME])
        rows: list[dict] = by_id[band_id]['rows']
        while len(rows) <= row_number:
            rows.append({'title': '', 'modules': []})
        rows[row_number]['modules'].append(number)
    ranked: list[int] = by_id['core']['rows'][0]['modules']
    ranked.sort(key=lambda number: core_order.index(graph.nodes[number][NAME].split('/')[2]))
    for band in bands:
        for row in band['rows']:  # type: ignore[union-attr]
            if not row.get('ranked'):
                row['modules'].sort(key=lambda number: graph.nodes[number][NAME])
    return bands, core_order, by_id


def against_summary(graph: Graph, bands: list[dict[str, object]], by_id: dict[str, dict],
                    commit: str) -> dict[str, object]:
    """Which areas name which, and which of those go against the layer
    order: small enough to keep per snapshot."""
    band_of: dict[int, int] = {}
    for band_number, band in enumerate(bands):
        for row in band['rows']:  # type: ignore[union-attr]
            for module in row['modules']:
                band_of[module] = band_number
    core_rank: dict[int, int] = {}
    for rank, module in enumerate(by_id['core']['rows'][0]['modules']):
        core_rank[module] = rank
    cache: dict[int, int] = {}
    pair_references: dict[tuple[int, int], int] = {}
    for source, flat in enumerate(graph.adjacency):
        if not flat:
            continue
        area_a: int = top_ancestor(graph, source, cache)
        for position in range(0, len(flat), 2):
            area_b: int = top_ancestor(graph, flat[position], cache)
            if area_a != area_b:
                key: tuple[int, int] = (area_a, area_b)
                pair_references[key] = pair_references.get(key, 0) + (flat[position + 1] >> COUNT_SHIFT)

    def is_against(area_a: int, area_b: int) -> bool:
        if 'gui_forms/generated' in (graph.nodes[area_a][NAME], graph.nodes[area_b][NAME]):
            return False
        if band_of[area_a] != band_of[area_b]:
            return band_of[area_b] > band_of[area_a]
        return area_a in core_rank and area_b in core_rank and core_rank[area_b] > core_rank[area_a]

    def short(area: int) -> str:
        return graph.nodes[area][NAME].replace('gui_forms/', '', 1)

    against: dict[str, int] = {}
    for (area_a, area_b), count in sorted(pair_references.items(), key=lambda item: (-item[1], item[0])):
        if is_against(area_a, area_b):
            against[short(area_a) + ' names ' + short(area_b)] = count
    return {'commit': commit[:9], 'pairs': len(pair_references), 'against': against}


def group_controls(graph: Graph, by_id: dict[str, dict], registry: list[dict[str, str]]) -> None:
    """The controls band's areas, grouped into families by the category most
    of their controls have."""
    by_type: dict[str, dict[str, str]] = {'gui_forms::' + control['type']: control for control in registry}
    cache: dict[int, int] = {}
    votes: dict[int, dict[str, list[dict[str, str]]]] = {}
    for number, node in enumerate(graph.nodes):
        top: int = top_ancestor(graph, number, cache)
        control: dict[str, str] | None = by_type.get(node[NAME]) if node[KIND] in ('class', 'struct') else None
        if control is not None:
            votes.setdefault(top, {}).setdefault(control['category'], []).append(control)
            graph.purposes[number] = control['purpose']
    families: dict[str, int] = {}
    row: dict = by_id['controls']['rows'][0]
    for module in row['modules']:
        categories: dict[str, list[dict[str, str]]] | None = votes.get(module)
        title: str = 'Shared machinery'
        if categories:
            title = max(categories, key=lambda name: len(categories[name]))
            mine: list[dict[str, str]] = [control for group in categories.values() for control in group]
            area: str = graph.nodes[module][NAME].split('/')[-1]
            lead: dict[str, str] = next((control for control in mine if control['id'] == area), mine[0])
            graph.about[module] = lead['purpose']
        if title not in families:
            families[title] = graph.add('family', title, -1, graph.empty, graph.empty)
        graph.nodes[module][PARENT] = families[title]
    row['modules'] = sorted(families.values(), key=lambda number: graph.nodes[number][NAME])


def group_core(graph: Graph, by_id: dict[str, dict], table: dict[str, object]) -> None:
    """Core's unranked areas, grouped by the layer each serves; an area the
    table does not name goes to the last group."""
    layers: list[dict[str, object]] = table['layers']  # type: ignore[assignment]
    row: dict = by_id['core']['rows'][1]
    where: dict[str, int] = {}
    for layer_number, layer in enumerate(layers):
        for area in layer['areas']:  # type: ignore[union-attr]
            where[area] = layer_number
    made: dict[int, int] = {}
    for module in row['modules']:
        layer_number: int = where.get(graph.nodes[module][NAME].split('/')[-1], len(layers) - 1)
        if layer_number not in made:
            made[layer_number] = graph.add('family', str(layers[layer_number]['title']), -1, graph.empty,
                                           graph.empty)
            graph.about[made[layer_number]] = str(layers[layer_number]['about'])
        graph.nodes[module][PARENT] = made[layer_number]
    row['modules'] = [made[layer_number] for layer_number in sorted(made)]
    row['fixed'] = True
    row['title'] = 'not ranked against each other, by the layer each serves (draft table)'


def short_name(name: str) -> str:
    cut: int = name.rfind('::')
    if cut >= 0 and 'operator' not in name:
        return name[cut + 2:]
    return name


def namespace_label(namespace: str) -> str:
    if not namespace:
        return 'global functions and values'
    segments: list[str] = namespace.split('::')
    if '(anonymous' in namespace:
        outer: list[str] = [segment for segment in segments if '(anonymous' not in segment]
        last: str = outer[-1] if outer else ''
        return 'file-local helpers' + (' · ' + last if last and last != 'gui_forms' else '')
    return '::'.join(segments[-2:]) + ' functions and values'


def make_group(graph: Graph, parent: int, name: str, note: str, members: list[int]) -> int:
    group: int = graph.add('group', name, parent, graph.nodes[parent][COMPONENT], graph.nodes[parent][NAMESPACE])
    graph.notes[group] = note
    for member in members:
        graph.nodes[member][PARENT] = group
    return group


def group_alike(graph: Graph, parent: int, members: list[int], first_words: int) -> None:
    """Names that share their first words belong together."""
    if len(members) <= GROUP_MEMBER_LIMIT:
        return
    for words in range(first_words, first_words + GROUP_WORD_STEPS + 1):
        by_key: dict[str, list[int]] = {}
        for member in members:
            key: str = '_'.join(short_name(graph.nodes[member][NAME]).split('_')[:words])
            by_key.setdefault(key, []).append(member)
        biggest: int = max(len(listed) for listed in by_key.values())
        shared: int = sum(1 for listed in by_key.values() if len(listed) >= GROUP_SHARED_MINIMUM)
        if shared < 2 or biggest > len(members) * GROUP_SHARE_LIMIT:
            continue
        for key, listed in by_key.items():
            if len(listed) >= GROUP_SHARED_MINIMUM:
                group: int = make_group(graph, parent, key + '_…', 'names that begin alike', listed)
                group_alike(graph, group, listed, words + 1)
        return


def group_names(graph: Graph) -> None:
    """The members of a large class by defining component, an area's loose
    functions and values by namespace, long lists by shared words."""
    under: dict[int, list[int]] = {}
    for number, node in enumerate(graph.nodes):
        if node[PARENT] >= 0:
            under.setdefault(node[PARENT], []).append(number)
    for parent, members in under.items():
        parent_kind: str = graph.nodes[parent][KIND]
        if parent_kind in CLASS_KINDS:
            if len(members) <= GROUP_MEMBER_LIMIT:
                continue
            by_component: dict[int, list[int]] = {}
            for member in members:
                by_component.setdefault(graph.nodes[member][COMPONENT], []).append(member)
            if len(by_component) >= 2:
                for component, listed in by_component.items():
                    name: str = graph.strings[component] or 'area root'
                    group: int = make_group(graph, parent, name, 'members defined in this part', listed)
                    group_alike(graph, group, listed, 1)
            else:
                group_alike(graph, parent, members, 1)
        elif parent_kind in ('module', 'component'):
            loose: list[int] = [member for member in members if graph.nodes[member][KIND] not in CLASS_KINDS]
            if len(loose) <= GROUP_LOOSE_LIMIT:
                continue
            by_namespace: dict[int, list[int]] = {}
            for member in loose:
                by_namespace.setdefault(graph.nodes[member][NAMESPACE], []).append(member)
            if len(by_namespace) >= 2:
                for namespace, listed in by_namespace.items():
                    if len(listed) >= 2:
                        text: str = graph.strings[namespace]
                        group = make_group(graph, parent, namespace_label(text),
                                           'namespace ' + (text or '(global)'), listed)
                        group_alike(graph, group, listed, 1)
            else:
                group_alike(graph, parent, loose, 1)


# Order -----------------------------------------------------------------------

def tree_order(graph: Graph, bands: list[dict[str, object]]) -> tuple[list[int], list[list[int]], list[int]]:
    """The new number of every row: depth first from the bands' cards,
    children in row order. Returns the order (new number to old), the old
    children lists and the old rows' leaf counts."""
    count: int = len(graph.nodes)
    children: list[list[int]] = [[] for _ in range(count)]
    roots: list[int] = []
    for number, node in enumerate(graph.nodes):
        if node[PARENT] >= 0:
            children[node[PARENT]].append(number)
        else:
            roots.append(number)
    leaves: list[int] = [0] * count
    # Children always follow their parents in a post-order of the roots.
    stack: list[tuple[int, bool]] = [(root, False) for root in reversed(roots)]
    while stack:
        number, done = stack.pop()
        if done:
            leaves[number] = sum(leaves[child] for child in children[number]) if children[number] else 1
            continue
        stack.append((number, True))
        for child in children[number]:
            stack.append((child, False))
    first: list[int] = []
    seen: set[int] = set()
    for band in bands:
        for row in band['rows']:  # type: ignore[union-attr]
            for module in row['modules']:
                if module not in seen:
                    seen.add(module)
                    first.append(module)
    for root in roots:
        if root not in seen:
            first.append(root)
    order: list[int] = []
    walk: list[int] = list(reversed(first))
    while walk:
        number = walk.pop()
        order.append(number)
        walk.extend(reversed(children[number]))
    if len(order) != count:
        raise RuntimeError('the tree has a cycle or a row outside it')
    return order, children, leaves


# Packing -----------------------------------------------------------------------

def put_unsigned(out: bytearray, value: int) -> None:
    if value < 0:
        raise ValueError('negative varint')
    while value >= 0x80:
        out.append((value & 0x7F) | 0x80)
        value >>= 7
    out.append(value)


def zigzag(value: int) -> int:
    return value * 2 if value >= 0 else -value * 2 - 1


def joined(texts: list[str]) -> bytes:
    for text in texts:
        if '\0' in text:
            raise ValueError('text holds a NUL: ' + repr(text))
    return '\0'.join(texts).encode('utf-8')


def container(sections: list[tuple[str, bytes]]) -> bytes:
    out: bytearray = bytearray(CONTAINER_MAGIC)
    out.append(CONTAINER_FORMAT)
    for name, payload in sections:
        encoded: bytes = name.encode('ascii')
        put_unsigned(out, len(encoded))
        out += encoded
        put_unsigned(out, len(payload))
        out += payload
    return gzip.compress(bytes(out), 9, mtime=0)


def edge_sections(sources: list[int], targets_of: dict[int, dict[int, dict[int, int]]]) -> list[tuple[str, bytes]]:
    """Three sections, each walked in step: targets (per source in order, the
    number of distinct targets, then per target in ascending order its
    distance from the previous target, the first as a zigzag difference
    from the source), masks (one kind mask byte per target) and counts
    (count - 1 for each set bit of each mask, lowest bit first). Apart, each
    stream compresses better than the three interleaved."""
    targets_out: bytearray = bytearray()
    masks_out: bytearray = bytearray()
    counts_out: bytearray = bytearray()
    for source in sources:
        targets: dict[int, dict[int, int]] = targets_of.get(source, {})
        put_unsigned(targets_out, len(targets))
        previous: int | None = None
        for target in sorted(targets):
            if previous is None:
                put_unsigned(targets_out, zigzag(target - source))
            else:
                put_unsigned(targets_out, target - previous - 1)
            previous = target
            bits: dict[int, int] = targets[target]
            mask: int = 0
            for bit in bits:
                mask |= bit
            masks_out.append(mask)
            for bit in sorted(bits):
                put_unsigned(counts_out, bits[bit] - 1)
    return [('targets', bytes(targets_out)), ('masks', bytes(masks_out)), ('counts', bytes(counts_out))]


class Packed:
    """The renumbered graph and the tables both data files are made from."""

    def __init__(self, graph: Graph, order: list[int], leaves_old: list[int]) -> None:
        self.graph: Graph = graph
        self.order: list[int] = order
        self.new: list[int] = [0] * len(order)
        for new_number, old_number in enumerate(order):
            self.new[old_number] = new_number
        count: int = len(order)
        self.kind: list[str] = [graph.nodes[old][KIND] for old in order]
        self.name: list[str] = [graph.nodes[old][NAME] for old in order]
        self.parent: list[int] = []
        for old in order:
            parent: int = graph.nodes[old][PARENT]
            self.parent.append(self.new[parent] if parent >= 0 else -1)
        self.leaves: list[int] = [leaves_old[old] for old in order]
        self.children: list[list[int]] = [[] for _ in range(count)]
        for number in range(count):
            if self.parent[number] >= 0:
                self.children[self.parent[number]].append(number)
        # The viewer's order of children: symbol count, then name.
        for listed in self.children:
            listed.sort(key=lambda child: (-self.leaves[child], self.name[child]))
        self.targets: dict[int, dict[int, dict[int, int]]] = {}
        for old, flat in enumerate(graph.adjacency):
            if not flat:
                continue
            source: int = self.new[old]
            slot: dict[int, dict[int, int]] = self.targets.setdefault(source, {})
            for position in range(0, len(flat), 2):
                target: int = self.new[flat[position]]
                packed: int = flat[position + 1]
                bits: dict[int, int] = slot.setdefault(target, {})
                bit: int = packed & KIND_MASK
                bits[bit] = bits.get(bit, 0) + (packed >> COUNT_SHIFT)
        self.module_of: list[int] = [-1] * count
        for number in range(count):
            parent = self.parent[number]
            if self.kind[number] == 'module':
                self.module_of[number] = number
            elif parent >= 0:
                self.module_of[number] = self.module_of[parent]
        kinds: list[str] = sorted(set(self.kind))
        self.kinds: list[str] = kinds
        notes: list[str] = sorted(set(graph.notes.values()))
        self.notes: list[str] = notes

    def remap(self, table: dict[int, str]) -> dict[str, str]:
        return {str(self.new[old]): text for old, text in sorted(table.items(), key=lambda item: self.new[item[0]])}

    def note_number(self, number: int) -> int:
        text: str | None = self.graph.notes.get(self.order[number])
        return 0 if text is None else self.notes.index(text) + 1

    def node_columns(self, numbers: list[int], with_places: bool) -> list[tuple[str, bytes]]:
        graph: Graph = self.graph
        kind_index: dict[str, int] = {kind: position for position, kind in enumerate(self.kinds)}
        kinds: bytearray = bytearray()
        parents: bytearray = bytearray()
        components: bytearray = bytearray()
        namespaces: bytearray = bytearray()
        notes: bytearray = bytearray()
        files: bytearray = bytearray()
        lines: bytearray = bytearray()
        spans: bytearray = bytearray()
        flags: bytearray = bytearray()
        previous_file: int = 0
        previous_line: int = 0
        for number in numbers:
            row: list = graph.nodes[self.order[number]]
            kinds.append(kind_index[self.kind[number]])
            parent: int = self.parent[number]
            put_unsigned(parents, number - parent if parent >= 0 else 0)
            put_unsigned(components, row[COMPONENT])
            put_unsigned(namespaces, row[NAMESPACE])
            put_unsigned(notes, self.note_number(number))
            if with_places:
                file_value: int = row[FILE] + 1
                put_unsigned(files, zigzag(file_value - previous_file))
                base: int = previous_line if file_value == previous_file else 0
                put_unsigned(lines, zigzag(row[LINE0] - base))
                put_unsigned(spans, max(0, row[LINE1] - row[LINE0]))
                put_unsigned(flags, row[FLAGS])
                previous_file = file_value
                previous_line = row[LINE0]
        sections: list[tuple[str, bytes]] = [
            ('names', joined([self.name[number] for number in numbers])),
            ('kind', bytes(kinds)), ('parent', bytes(parents)), ('note', bytes(notes))]
        if with_places:
            sections += [('component', bytes(components)), ('namespace', bytes(namespaces)),
                         ('file', bytes(files)), ('line', bytes(lines)), ('span', bytes(spans)),
                         ('flags', bytes(flags))]
        return sections

    def summary_nodes(self) -> list[int]:
        """The cards, and the children each closed card previews."""
        chosen: set[int] = set()
        for number in range(len(self.kind)):
            if self.parent[number] < 0 or self.kind[number] in CARD_KINDS:
                chosen.add(number)
        for number in list(chosen):
            if self.kind[number] not in CARD_KINDS:
                continue
            if self.kind[number] == 'module' and self.leaves[number] < COMPACT_LEAVES:
                continue
            for child in self.children[number][:PREVIEW_CHILDREN]:
                chosen.add(child)
        return sorted(chosen)

    def summary_targets(self, chosen: list[int]) -> dict[int, dict[int, dict[int, int]]]:
        """References lifted to areas (between areas), and inside an area to
        its previewed children (between them)."""
        chosen_set: set[int] = set(chosen)
        lifted: dict[int, dict[int, dict[int, int]]] = {}

        def add(source: int, target: int, bits: dict[int, int]) -> None:
            slot: dict[int, int] = lifted.setdefault(source, {}).setdefault(target, {})
            for bit, count in bits.items():
                slot[bit] = slot.get(bit, 0) + count

        def child_under(number: int, module: int) -> int:
            while self.parent[number] != module:
                number = self.parent[number]
            return number

        for source, targets in self.targets.items():
            module_a: int = self.module_of[source]
            if module_a < 0:
                continue
            for target, bits in targets.items():
                module_b: int = self.module_of[target]
                if module_b < 0:
                    continue
                if module_a != module_b:
                    add(module_a, module_b, bits)
                    continue
                if source == module_a or target == module_a:
                    continue
                child_a: int = child_under(source, module_a)
                child_b: int = child_under(target, module_a)
                if child_a != child_b and child_a in chosen_set and child_b in chosen_set:
                    add(child_a, child_b, bits)
        return lifted


def remap_bands(bands: list[dict[str, object]], new: list[int]) -> list[dict[str, object]]:
    out: list[dict[str, object]] = []
    for band in bands:
        rows: list[dict[str, object]] = []
        for row in band['rows']:  # type: ignore[union-attr]
            copied: dict[str, object] = dict(row)
            copied['modules'] = [new[module] for module in row['modules']]
            rows.append(copied)
        copied_band: dict[str, object] = dict(band)
        copied_band['rows'] = rows
        out.append(copied_band)
    return out


def script_text(name: str, payload: bytes) -> str:
    return ('/* GUI.Forms structure viewer data (' + name + '), written by '
            'tools/structure_viewer/structure_viewer.py; do not edit. */\n'
            '(self.GFStructure = self.GFStructure || {}).' + name + ' = "'
            + base64.b64encode(payload).decode('ascii') + '";\n')


# Main sequence -----------------------------------------------------------------

def read_snapshots() -> dict[str, object]:
    snapshots: dict[str, object] = {}
    if SNAPSHOT_DIRECTORY.is_dir():
        for path in sorted(SNAPSHOT_DIRECTORY.glob('*.json')):
            snapshots[path.stem] = json.loads(path.read_text(encoding='utf-8'))
    return snapshots


def write_text(destination: Path, text: str) -> Path:
    destination.parent.mkdir(parents=True, exist_ok=True)
    with destination.open('w', encoding='utf-8', newline='\n') as stream:
        stream.write(text)
    return destination


def write_code(directory: Path, files: list[str], repositories: dict[str, tuple[Path, str]]) -> int:
    written: int = 0
    for root, (repository, commit) in repositories.items():
        wanted: list[str] = [path.split(':', 1)[1] for path in files if path.startswith(root + ':')]
        request: bytes = ''.join(commit + ':' + path + '\n' for path in wanted).encode('utf-8')
        output: bytes = git(repository, ['cat-file', '--batch'], request)
        position: int = 0
        for path in wanted:
            end: int = output.index(b'\n', position)
            header: list[bytes] = output[position:end].split()
            position = end + 1
            if header[-1] == b'missing':
                continue
            size: int = int(header[2])
            target: Path = directory / root / path
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(output[position:position + size])
            position += size + 1
            written += 1
    return written


def main(arguments: list[str]) -> int:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(
        description='Pack the audit symbol graph for the structure viewer.')
    parser.add_argument('--export', type=Path, required=True)
    parser.add_argument('--gui-forms', type=Path, default=Path('.'))
    parser.add_argument('--stx', type=Path, required=True)
    parser.add_argument('--stxlib', type=Path, required=True)
    parser.add_argument('--revision', help='gui_forms commit, when the export records none')
    parser.add_argument('--docs', type=Path, metavar='DOCS_DIRECTORY')
    parser.add_argument('--output', type=Path, metavar='DIRECTORY')
    parser.add_argument('--code', type=Path, metavar='DIRECTORY')
    options: argparse.Namespace = parser.parse_args(arguments)
    if options.docs is None and options.output is None and options.code is None:
        parser.error('give --docs, --output or --code')

    export: dict[str, object] = json.loads(gzip.decompress(options.export.read_bytes()))
    if export.get('format') != EXPORT_FORMAT:
        print('the export is not format %d' % EXPORT_FORMAT, file=sys.stderr)
        return 2
    recorded: str = str(export.get('meta', {}).get('gui_forms', ''))  # type: ignore[union-attr]
    revision: str = recorded or options.revision or 'HEAD'
    gui_forms_commit: str = git(options.gui_forms, ['rev-parse', '--verify', revision + '^{commit}']).decode().strip()
    manifest: str = git(options.gui_forms, ['show', gui_forms_commit + ':manifests/layers.toml']).decode('utf-8')
    stx_commit: str = lock_commit(git(options.gui_forms, ['show', gui_forms_commit + ':stx.lock']).decode('utf-8'))
    stxlib_commit: str = lock_commit(git(options.stx, ['show', stx_commit + ':stxlib.lock']).decode('utf-8'))
    registry: list[dict[str, str]] = json.loads(
        git(options.gui_forms, ['show', gui_forms_commit + ':manifests/controls.json']))['controls']
    table: dict[str, object] = json.loads((TOOL_DIRECTORY / CORE_LAYERS).read_text(encoding='utf-8'))

    graph: Graph = Graph(export)
    bands, core_order, by_id = place_bands(graph, manifest)
    snapshot: dict[str, object] = against_summary(graph, bands, by_id, gui_forms_commit)
    group_controls(graph, by_id, registry)
    group_core(graph, by_id, table)
    bands = [band for band in bands if any(row['modules'] for row in band['rows'])]  # type: ignore[union-attr]
    group_names(graph)
    order, _, leaves_old = tree_order(graph, bands)
    packed: Packed = Packed(graph, order, leaves_old)

    write_text(SNAPSHOT_DIRECTORY / (gui_forms_commit[:9] + '.json'), json.dumps(snapshot, indent=1) + '\n')
    no_rank: list[int] = [packed.new[number] for number, node in enumerate(graph.nodes)
                          if node[KIND] == 'module' and node[NAME] == 'gui_forms/generated']
    meta: dict[str, object] = {
        'commits': {'gui_forms': gui_forms_commit, 'stx': stx_commit, 'stxlib': stxlib_commit},
        'source': {'gui_forms': GITHUB_ADDRESS},
        'counts': graph.counts, 'nodes': len(order), 'kinds': packed.kinds, 'notes': packed.notes,
        'edge_kinds': EDGE_KIND_NAMES, 'bands': remap_bands(bands, packed.new), 'core_order': core_order,
        'norank': no_rank, 'exceptions': manifest_exceptions(manifest),
        'about': packed.remap(graph.about), 'summary': snapshot, 'snapshots': read_snapshots()}

    every: list[int] = list(range(len(order)))
    symbols: bytes = container(
        [('meta', json.dumps({'purposes': packed.remap(graph.purposes)}, separators=(',', ':')).encode('utf-8'))]
        + packed.node_columns(every, True)
        + [('strings', joined(graph.strings)), ('files', joined(graph.files)),
           ] + edge_sections(every, packed.targets))
    chosen: list[int] = packed.summary_nodes()
    identities: bytearray = bytearray()
    leaves: bytearray = bytearray()
    child_counts: bytearray = bytearray()
    previous: int = -1
    for number in chosen:
        put_unsigned(identities, number - previous - 1)
        previous = number
        put_unsigned(leaves, packed.leaves[number])
        put_unsigned(child_counts, len(packed.children[number]))
    summary: bytes = container(
        [('meta', json.dumps(meta, separators=(',', ':'), ensure_ascii=False).encode('utf-8')),
         ('ids', bytes(identities))]
        + packed.node_columns(chosen, False)
        + [('leaves', bytes(leaves)), ('children', bytes(child_counts)),
           ] + edge_sections(chosen, packed.summary_targets(chosen)))

    viewer: str = (TOOL_DIRECTORY / VIEWER_TEMPLATE).read_text(encoding='utf-8')
    page: str = (TOOL_DIRECTORY / PAGE_TEMPLATE).read_text(encoding='utf-8')
    outputs: list[Path] = []
    for directory in (options.docs / DOCS_SUBDIRECTORY if options.docs else None, options.output):
        if directory is None:
            continue
        outputs.append(write_text(directory / VIEWER_TEMPLATE, viewer))
        outputs.append(write_text(directory / SUMMARY_FILE, script_text('summary', summary)))
        outputs.append(write_text(directory / SYMBOLS_FILE, script_text('symbols', symbols)))
        outputs.append(write_text(directory / 'index.html', page))
    print('gui_forms %s, stx %s, STXlib %s: %d nodes (%d groups added), %d symbols, %d pairs' % (
        gui_forms_commit[:9], stx_commit[:9], stxlib_commit[:9], len(order), len(graph.notes),
        graph.counts['entities'], graph.counts['edges']))
    print('summary: %d nodes, %s bytes compressed; symbols: %s bytes compressed' % (
        len(chosen), format(len(summary), ','), format(len(symbols), ',')))
    print('against rank: %d of %d area pairs' % (len(snapshot['against']), snapshot['pairs']))  # type: ignore[arg-type]
    if options.code is not None:
        repositories: dict[str, tuple[Path, str]] = {
            'gui_forms': (options.gui_forms, gui_forms_commit), 'stx': (options.stx, stx_commit),
            'stxlib': (options.stxlib, stxlib_commit)}
        print('sources written: %d of %d' % (write_code(options.code, graph.files, repositories), len(graph.files)))
    for destination in outputs:
        print('wrote %s (%s bytes)' % (destination, format(destination.stat().st_size, ',')))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
