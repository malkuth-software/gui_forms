#!/usr/bin/env python3
"""Draws the interdependency diagrams of the STXC integrity document from the
ecosystem audit's data, and counts the document's claims by status.

    python3 -B docs/integrity/generate_diagrams.py [--analysis FILE] [--meta FILE] [--out DIR] [--check]
    python3 -B docs/integrity/generate_diagrams.py --claims [--check]

Inputs (nothing here is drawn by hand):
- the audit's analysis (default ~/Developer/work/audit/out/analysis.json,
  written by the audit's tools/analyze.py): the module graph, the six-way
  coupling of the core areas, the principal classes' friend lists and
  STXlib's own area cycle;
- the audit run's metadata (default ~/Developer/work/audit/tools/report/
  meta.json): the commits the audit read;
- required_bounds.toml beside this script: the bounds the design still
  requires of the six areas (the seed of the R5 table).

Outputs, in diagrams/ beside this script:
- layer_map.svg          the module graph folded into its layer groups;
- module_cycles.svg      the strongly connected sets among the library's
                         modules and among the core areas;
- six_area_today.svg     the six-area design matrix in the audit's best order;
- six_area_bounds.svg    the same areas in the required order, each cell
                         with its required bound and today's count;
- friend_bounds.svg      the principal classes' friend lists by kind;
- stxlib_areas.svg       STXlib's seven-area cycle as a matrix;
- audit_digest.json      every number the document quotes from the audit,
                         with the input's SHA-256 and the commits it read.

--check writes nothing: it regenerates in memory and fails (exit 1) when a
committed output differs, or when the input's hash is not the digest's.
--claims reads STXC.md beside this script and counts the claim rows (a table
row whose first cell is a claim id such as `UAF-3`) by their status (the
last cell: CI, INT, REC, PEND or GAP); with --check it fails when the counts
differ from the table between the `claim-counts` markers in STXC.md.

Every SVG carries its own background and switches its palette with
prefers-color-scheme, so it reads on a light or a dark page.

Python 3.11 or later, standard library only.
"""
from __future__ import annotations

import argparse
from dataclasses import dataclass
import hashlib
import html
import itertools
import json
import math
from pathlib import Path
import re
import sys
import tomllib

HERE: Path = Path(__file__).resolve().parent
DEFAULT_ANALYSIS: Path = Path('~/Developer/work/audit/out/analysis.json').expanduser()
DEFAULT_META: Path = Path('~/Developer/work/audit/tools/report/meta.json').expanduser()
DIAGRAMS: str = 'diagrams'
STATUSES: tuple[str, ...] = ('CI', 'INT', 'REC', 'PEND', 'GAP')

# The audit page's layer groups (the audit's tools/report/template.html,
# GROUPS), lowest first, with the same membership rules.
PROGRAM_MODULES: re.Pattern[str] = re.compile(r'^gui_forms/(demo|lab|tools|examples|stx_fontpack|modules|benchmarks|fuzz)')
PLATFORM_MODULES: re.Pattern[str] = re.compile(r'^gui_forms/(surface|host|render|runtime|platform|audio)(/|$)')
GROUP_NAMES: tuple[str, ...] = ('STXlib', 'stx packages', 'Skia fork', 'core', 'platform', 'controls', 'C ABI',
                                'generated', 'Gallery model', 'in-tree programs', 'devkit', 'tests')
# The page counts a cell as against the layering only for rows below this
# index (programs, the devkit and the tests may name anything).
LAYERED_ROWS: int = 10


def group_of(module: str) -> int:
    """The layer group of an audit module, as the audit page assigns it."""
    if module.startswith('stxlib/'):
        return 0
    if module == 'stx/stx_skia/skia':
        return 2
    if module.startswith('stx/'):
        return 1
    if module.startswith('gui_forms/core/') or module.startswith('gui_forms/api/'):
        return 3
    if PLATFORM_MODULES.match(module) is not None:
        return 4
    if module.startswith('gui_forms/controls/') or module == 'gui_forms/plots':
        return 5
    if module == 'gui_forms/abi':
        return 6
    if module == 'gui_forms/generated':
        return 7
    if module == 'gui_forms/gallery':
        return 8
    if PROGRAM_MODULES.match(module) is not None:
        return 9
    if module.startswith('devkit'):
        return 10
    if module == 'tests' or module.startswith('tests'):
        return 11
    return 9


# ---- SVG ---------------------------------------------------------------------

STYLE: str = """
<style>
svg { --bg:#ffffff; --ink:#1a1a1a; --ink2:#555b63; --rule:#c9ced6; --diag:#eceef1;
      --b1:#dbe8f6; --b2:#a9c8ea; --b3:#3f7fc4; --b4:#1d4f8f;
      --w1:#fbe1d0; --w2:#f3ae84; --w3:#d9622f; --w4:#a5350f;
      --amber:#f2c14e; --amber-ink:#1a1a1a; --forbid:#f4f5f7; --lo:#111111; --hi:#ffffff; }
@media (prefers-color-scheme: dark) {
  svg { --bg:#15171b; --ink:#e9eaec; --ink2:#a4aab3; --rule:#3a3f47; --diag:#24272d;
        --b1:#1b2b40; --b2:#26466c; --b3:#5c95d6; --b4:#9cc4f0;
        --w1:#3f2417; --w2:#6f3a1f; --w3:#e47a48; --w4:#f6ae86;
        --amber:#c9971f; --amber-ink:#111111; --forbid:#1d2025; --lo:#eeeeee; --hi:#111111; }
}
text { font-family: -apple-system, "Segoe UI", system-ui, sans-serif; fill: var(--ink); }
.bg { fill: var(--bg); }
.title { font-size: 15px; font-weight: 600; }
.note { font-size: 11px; fill: var(--ink2); }
.label { font-size: 12px; }
.num { font-size: 11px; font-variant-numeric: tabular-nums; }
.small { font-size: 10px; }
.rule { stroke: var(--rule); stroke-width: 1; fill: none; }
.diag { fill: var(--diag); }
.empty { fill: var(--bg); }
.b1 { fill: var(--b1); } .b2 { fill: var(--b2); } .b3 { fill: var(--b3); } .b4 { fill: var(--b4); }
.w1 { fill: var(--w1); } .w2 { fill: var(--w2); } .w3 { fill: var(--w3); } .w4 { fill: var(--w4); }
.amber { fill: var(--amber); } .forbid { fill: var(--forbid); }
.lo { fill: var(--lo); } .hi { fill: var(--hi); } .amber-ink { fill: var(--amber-ink); }
.warn { fill: var(--w4); font-weight: 600; }
.dashed { stroke: var(--ink2); stroke-width: 1.2; stroke-dasharray: 4 3; fill: none; }
.solid { stroke: var(--ink); stroke-width: 1.4; fill: none; }
.bar-b { fill: var(--b3); } .bar-w { fill: var(--w3); } .bar-a { fill: var(--amber); } .bar-n { fill: var(--rule); }
</style>
"""


class Svg:
    """A small SVG writer: elements are appended as text, in drawing order."""

    def __init__(self, width: int, height: int, title: str, description: str) -> None:
        self.width: int = width
        self.height: int = height
        self.parts: list[str] = [
            f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {width} {height}" width="{width}" '
            f'height="{height}" role="img" aria-labelledby="t d">',
            f'<title id="t">{html.escape(title)}</title>',
            f'<desc id="d">{html.escape(description)}</desc>',
            STYLE.strip(),
            f'<rect class="bg" x="0" y="0" width="{width}" height="{height}"/>',
        ]

    def rect(self, x: float, y: float, w: float, h: float, cls: str) -> None:
        self.parts.append(f'<rect class="{cls}" x="{x:g}" y="{y:g}" width="{w:g}" height="{h:g}"/>')

    def line(self, x1: float, y1: float, x2: float, y2: float, cls: str = 'rule') -> None:
        self.parts.append(f'<line class="{cls}" x1="{x1:g}" y1="{y1:g}" x2="{x2:g}" y2="{y2:g}"/>')

    def text(self, x: float, y: float, content: str, cls: str, anchor: str = 'start', rotate: bool = False) -> None:
        transform: str = f' transform="rotate(-90 {x:g} {y:g})"' if rotate else ''
        self.parts.append(f'<text class="{cls}" x="{x:g}" y="{y:g}" text-anchor="{anchor}"{transform}>'
                          f'{html.escape(content)}</text>')

    def finish(self) -> str:
        return '\n'.join(self.parts + ['</svg>']) + '\n'


def step_of(value: int, maximum: int) -> int:
    """A shade step 1 to 4 on a logarithmic scale; 0 for no value."""
    if value <= 0 or maximum <= 0:
        return 0
    position: float = math.log(1 + value) / math.log(1 + maximum)
    return min(4, 1 + int(position * 4))


def fill_and_ink(value: int, maximum: int, upward: bool) -> tuple[str, str]:
    step: int = step_of(value, maximum)
    if step == 0:
        return 'empty', 'lo'
    family: str = 'w' if upward else 'b'
    return f'{family}{step}', ('hi' if step >= 3 else 'lo')


def thousands(value: int) -> str:
    return f'{value:,}'


# ---- the drawings ------------------------------------------------------------

@dataclass
class Matrix:
    labels: list[str]
    values: list[list[int]]
    extra: list[list[str]]


def draw_matrix(title: str, description: str, matrix: Matrix, notes: list[str], upward_rows: int,
                label_width: int = 150, cell: int = 84) -> str:
    """A design matrix: row uses column, lowest area first; cells above the
    diagonal (a lower area naming a higher one) are warm, below cool."""
    count: int = len(matrix.labels)
    top: int = 118
    left: int = label_width
    width: int = left + count * cell + 24
    height: int = top + count * cell + 24 + 16 * len(notes)
    svg: Svg = Svg(width, height, title, description)
    svg.text(16, 26, title, 'title')
    svg.text(16, 44, 'Row uses column. Lowest area first: below the diagonal is downward (allowed), above is upward.', 'note')
    maximum: int = max([matrix.values[i][j] for i in range(count) for j in range(count) if i != j] + [1])
    index: int
    for index, label in enumerate(matrix.labels):
        words: list[str] = label.split(' ')
        if len(label) > 10 and len(words) > 1:
            svg.text(left + index * cell + cell / 2, top - 22, ' '.join(words[:-1]), 'label', 'middle')
            svg.text(left + index * cell + cell / 2, top - 8, words[-1], 'label', 'middle')
        else:
            svg.text(left + index * cell + cell / 2, top - 8, label, 'label', 'middle')
        svg.text(left - 10, top + index * cell + cell / 2 + 4, label, 'label', 'end')
    for i in range(count):
        for j in range(count):
            x: float = left + j * cell
            y: float = top + i * cell
            value: int = matrix.values[i][j]
            if i == j:
                svg.rect(x, y, cell, cell, 'diag')
                svg.text(x + cell / 2, y + cell / 2 + 4, thousands(value), 'num', 'middle')
                continue
            upward: bool = j > i and i < upward_rows
            fill, ink = fill_and_ink(value, maximum, upward)
            svg.rect(x, y, cell, cell, fill)
            if value:
                svg.text(x + cell / 2, y + cell / 2 + (0 if matrix.extra[i][j] else 4), thousands(value), f'num {ink}',
                         'middle')
            if matrix.extra[i][j]:
                svg.text(x + cell / 2, y + cell / 2 + 16, matrix.extra[i][j], f'small {ink}', 'middle')
    for index in range(count + 1):
        svg.line(left, top + index * cell, left + count * cell, top + index * cell)
        svg.line(left + index * cell, top, left + index * cell, top + count * cell)
    line_y: int = top + count * cell + 22
    note: str
    for note in notes:
        svg.text(16, line_y, note, 'note')
        line_y += 16
    return svg.finish()


def layer_map(analysis: dict) -> tuple[str, dict]:
    nodes: dict[str, int] = {node['id']: group_of(node['id']) for node in analysis['module_graph']['nodes']}
    size: list[int] = [0] * len(GROUP_NAMES)
    for group in nodes.values():
        size[group] += 1
    values: list[list[int]] = [[0] * len(GROUP_NAMES) for _ in GROUP_NAMES]
    edge: dict
    for edge in analysis['module_graph']['edges']:
        if edge['a'] in nodes and edge['b'] in nodes:
            values[nodes[edge['a']]][nodes[edge['b']]] += edge['pairs']
    upward: list[dict] = []
    for i in range(len(GROUP_NAMES)):
        for j in range(len(GROUP_NAMES)):
            if j > i and i < LAYERED_ROWS and values[i][j]:
                upward.append({'from': GROUP_NAMES[i], 'to': GROUP_NAMES[j], 'pairs': values[i][j]})
    labels: list[str] = [f'{name}' for name in GROUP_NAMES]
    extra: list[list[str]] = [[''] * len(GROUP_NAMES) for _ in GROUP_NAMES]
    for i in range(len(GROUP_NAMES)):
        extra[i][i] = ''
    notes: list[str] = [
        'Cell: distinct entity-to-entity references (calls, type uses, bases, member access) from the row\'s modules',
        'to the column\'s. Diagonal: references between different modules of one group (the audit does not count',
        'references inside one module). Warm cells are upward references (a lower layer naming a higher one);',
        'rows from the devkit and the tests are never counted as upward, as on the audit\'s page.',
        'Modules per group: ' + ', '.join(f'{GROUP_NAMES[k]} {size[k]}' for k in range(len(GROUP_NAMES))) + '.',
    ]
    text: str = draw_matrix('Layer map: the module graph folded into its layer groups',
                            'Module-level references of STXlib, stx, GUI.Forms, the devkit and the tests, summed by '
                            'layer group, from the ecosystem audit.',
                            Matrix(labels, values, extra), notes, LAYERED_ROWS, label_width=130, cell=78)
    digest: dict = {'groups': list(GROUP_NAMES), 'modules_per_group': size, 'matrix': values, 'upward': upward,
                    'upward_total': sum(item['pairs'] for item in upward)}
    return text, digest


def best_order(labels: list[str], weights: list[list[int]]) -> tuple[list[int], int]:
    """The permutation with the least weight above the diagonal (the audit's
    analyze.py rule), and that weight."""
    count: int = len(labels)
    best: tuple[int, tuple[int, ...]] | None = None
    permutation: tuple[int, ...]
    for permutation in itertools.permutations(range(count)):
        up: int = sum(weights[permutation[i]][permutation[j]] for i in range(count) for j in range(i + 1, count))
        if best is None or up < best[0]:
            best = (up, permutation)
    assert best is not None
    return list(best[1]), best[0]


def short_area(label: str) -> str:
    return label.replace('gui_forms/core/', '').replace('stxlib/', '').replace('gui_forms::', '')


def six_area_today(analysis: dict) -> tuple[str, dict]:
    areas: dict = analysis['coupling']['areas']
    labels: list[str] = areas['labels']
    order: list[int] = [labels.index(label) for label in areas['best_order']]
    targets: list[list[int]] = [[cell['targets'] for cell in row] for row in areas['cells']]
    private: list[list[int]] = [[cell['private'] for cell in row] for row in areas['cells']]
    values: list[list[int]] = [[targets[a][b] for b in order] for a in order]
    extra: list[list[str]] = [[(f'private {private[a][b]}' if private[a][b] and a != b else '') for b in order]
                              for a in order]
    names: list[str] = [short_area(labels[k]) for k in order]
    notes: list[str] = [
        'Cell: distinct entities of the column\'s area that definitions in the row\'s area name (the audit\'s',
        'tools/analyze.py; a definition belongs to the folder of the file it sits in). "private": of those, private or',
        'protected members of another class.',
        f'Order: the audit\'s best order (least weight above the diagonal). Above the diagonal: '
        f'{thousands(areas["feedback_weight"])} of {thousands(areas["off_diagonal_weight"])} cross-area entities.',
        f'Suh\'s reangularity R {areas["reangularity"]:.2f}, semangularity S {areas["semangularity"]:.2f} '
        f'(1 and 1 is uncoupled). Mutual pairs: {areas["mutual_pairs"]} of {areas["pairs_total"]}.',
    ]
    text: str = draw_matrix('The six core areas today', 'The six-way coupling of the core areas from the ecosystem '
                            'audit, in the order with the least upward weight.', Matrix(names, values, extra), notes,
                            len(names))
    digest: dict = {
        'labels': [short_area(label) for label in labels], 'best_order': names,
        'targets': targets, 'private': private, 'feedback_weight': areas['feedback_weight'],
        'off_diagonal_weight': areas['off_diagonal_weight'], 'reangularity': areas['reangularity'],
        'semangularity': areas['semangularity'], 'mutual_pairs': areas['mutual_pairs'],
        'pairs_total': areas['pairs_total'], 'sccs': [[short_area(x) for x in scc] for scc in areas['sccs']],
    }
    return text, digest


@dataclass
class Bound:
    status: str
    basis: str
    through: str
    private_through: str
    source: str


def read_bounds(path: Path) -> tuple[list[str], dict[tuple[str, str], Bound], dict]:
    data: dict = tomllib.loads(path.read_text(encoding='utf-8'))
    order: list[str] = list(data['order'])
    bounds: dict[tuple[str, str], Bound] = {}
    for i, row in enumerate(order):
        for j, column in enumerate(order):
            if i == j:
                continue
            default: str = 'allowed' if j < i else 'forbidden'
            bounds[(row, column)] = Bound(default, 'default', '', '', 'below the diagonal' if j < i else
                                          'upward, forbidden unless listed')
    entry: dict
    for entry in data.get('cell', []):
        key: tuple[str, str] = (entry['from'], entry['to'])
        if key not in bounds:
            raise SystemExit(f'required_bounds.toml: unknown cell {key}')
        bounds[key] = Bound(entry['status'], entry['basis'], entry.get('through', ''), entry.get('private_through', ''),
                            entry['source'])
    return order, bounds, data


def six_area_bounds(analysis: dict, bounds_path: Path) -> tuple[str, dict]:
    areas: dict = analysis['coupling']['areas']
    labels: list[str] = [short_area(label) for label in areas['labels']]
    order, bounds, data = read_bounds(bounds_path)
    if sorted(order) != sorted(labels):
        raise SystemExit('required_bounds.toml: order does not name the audit\'s six areas')
    index: dict[str, int] = {label: k for k, label in enumerate(labels)}
    targets: list[list[int]] = [[cell['targets'] for cell in row] for row in areas['cells']]
    private: list[list[int]] = [[cell['private'] for cell in row] for row in areas['cells']]
    count: int = len(order)
    cell: int = 112
    left: int = 130
    top: int = 120
    legend_lines: int = 10
    width: int = left + count * cell + 24
    height: int = top + count * cell + 30 + 16 * legend_lines
    svg: Svg = Svg(width, height, 'The six core areas: the bounds still required',
                   'Each cell of the six-area matrix in the required order, with the bound the design requires '
                   'and the audit\'s count today.')
    svg.text(16, 26, 'The six core areas: the bounds the design still requires', 'title')
    svg.text(16, 44, 'Row uses column, in the required order (lowest first). Each cell: the bound, then today\'s count.',
             'note')
    for k, label in enumerate(order):
        svg.text(left + k * cell + cell / 2, top - 8, label, 'label', 'middle')
        svg.text(left - 10, top + k * cell + cell / 2 + 4, label, 'label', 'end')
    violations: list[dict] = []
    private_crossings: list[dict] = []
    cells_digest: list[dict] = []
    for i, row in enumerate(order):
        for j, column in enumerate(order):
            x: float = left + j * cell
            y: float = top + i * cell
            today: int = targets[index[row]][index[column]]
            hidden: int = private[index[row]][index[column]]
            if i == j:
                svg.rect(x, y, cell, cell, 'diag')
                svg.text(x + cell / 2, y + cell / 2 + 4, f'{thousands(today)} inside', 'small', 'middle')
                continue
            bound: Bound = bounds[(row, column)]
            ink: str = 'lo'
            if bound.status == 'allowed':
                fill: str = 'b1'
                heading: str = 'allowed'
            elif bound.status == 'bounded':
                fill = 'amber'
                ink = 'amber-ink'
                heading = 'bounded'
            else:
                fill = 'forbid'
                heading = 'forbidden'
            svg.rect(x, y, cell, cell, fill)
            outline: str = 'solid' if bound.basis == 'ruled' else 'dashed'
            svg.rect(x + 3, y + 3, cell - 6, cell - 6, outline)
            svg.text(x + cell / 2, y + 22, heading, f'label {ink}', 'middle')
            if bound.through:
                svg.text(x + cell / 2, y + 38, 'via ' + bound.through.replace('detail::', ''), f'small {ink}', 'middle')
            elif bound.private_through:
                svg.text(x + cell / 2, y + 37, 'private only via', f'small {ink}', 'middle')
                svg.text(x + cell / 2, y + 49, bound.private_through, f'small {ink}', 'middle')
            today_class: str = f'num {ink}'
            if bound.status == 'forbidden' and today:
                today_class = 'num warn'
                violations.append({'from': row, 'to': column, 'today': today, 'basis': bound.basis,
                                   'source': bound.source})
            svg.text(x + cell / 2, y + 64, f'today {thousands(today)}', today_class, 'middle')
            if hidden:
                svg.text(x + cell / 2, y + 80, f'private {hidden}', 'small warn' if bound.status != 'bounded'
                         else f'small {ink}', 'middle')
                private_crossings.append({'from': row, 'to': column, 'private': hidden,
                                          'through': bound.private_through or bound.through or 'a named access class'})
            cells_digest.append({'from': row, 'to': column, 'status': bound.status, 'basis': bound.basis,
                                 'through': bound.through, 'private_through': bound.private_through,
                                 'today': today, 'private': hidden, 'source': bound.source})
    for k in range(count + 1):
        svg.line(left, top + k * cell, left + count * cell, top + k * cell)
        svg.line(left + k * cell, top, left + k * cell, top + count * cell)
    legend_y: int = top + count * cell + 26
    legend: list[tuple[str, str]] = [
        ('b1', 'allowed: a higher area naming a lower one; private members only through a named access class.'),
        ('amber', 'bounded: the one mutual pair by design (a control tree and its root); only through the named class.'),
        ('forbid', 'forbidden: the count must be 0. A count in warm ink is a reference the restructure must remove.'),
    ]
    for fill, words in legend:
        svg.rect(16, legend_y - 10, 14, 14, fill)
        svg.rect(16, legend_y - 10, 14, 14, 'rule')
        svg.text(38, legend_y + 1, words, 'note')
        legend_y += 18
    svg.rect(16, legend_y - 10, 14, 14, 'solid')
    svg.text(38, legend_y + 1, 'solid frame: follows from a ruling (STXC audit summary R1 to R3, ledger B8).', 'note')
    legend_y += 18
    svg.rect(16, legend_y - 10, 14, 14, 'dashed')
    svg.text(38, legend_y + 1, 'dashed frame: follows from the order proposed here and R5\'s no-upward rule, or is proposed for the',
             'note')
    legend_y += 14
    svg.text(38, legend_y + 1, 'R5 table; the owner confirms or changes it when R5 is written.', 'note')
    legend_y += 18
    svg.text(16, legend_y + 1, 'Counts: distinct entities named across the pair (the audit at GUI.Forms 6ebed1b4b); '
             '"private": private or protected members.', 'note')
    legend_y += 16
    svg.text(16, legend_y + 1, 'Source: docs/integrity/required_bounds.toml (bounds) and the audit\'s analysis.json '
             '(counts).', 'note')
    digest: dict = {'order': order, 'cells': cells_digest, 'violations': violations,
                    'violations_total': sum(item['today'] for item in violations),
                    'private_crossings': private_crossings,
                    'private_total': sum(item['private'] for item in private_crossings),
                    'private_rule': data.get('private_source', '')}
    return svg.finish(), digest


def friend_kind(name: str) -> str:
    if name.endswith('Capability'):
        return 'capability'
    if name.startswith('gui_forms::detail::') and name.endswith('Access'):
        return 'access'
    return 'other'


def friend_bounds(analysis: dict) -> tuple[str, dict]:
    friends: dict[str, list[str]] = analysis['coupling']['friends']
    classes: list[str] = list(friends.keys())
    rows: list[dict] = []
    for name in classes:
        kinds: dict[str, int] = {'capability': 0, 'access': 0, 'other': 0}
        others: list[str] = []
        for friend in friends[name]:
            kind: str = friend_kind(friend)
            kinds[kind] += 1
            if kind == 'other':
                others.append(friend.replace('gui_forms::', ''))
        rows.append({'class': name.replace('gui_forms::', ''), 'total': len(friends[name]), **kinds, 'others': others})
    maximum: int = max(row['total'] for row in rows)
    left: int = 160
    bar_width: int = 480
    top: int = 76
    row_height: int = 34
    width: int = left + bar_width + 300
    height: int = top + row_height * len(rows) + 110
    svg: Svg = Svg(width, height, 'Friend lists of the principal classes',
                   'How many friends each principal class names, by kind: capability mixins, named detail access '
                   'classes, and other classes or functions.')
    svg.text(16, 26, 'Friend lists of the principal classes, by kind', 'title')
    svg.text(16, 44, 'R2 requires each list to hold named access classes only (Control: ControlStorageAccess, '
             'ControlTreeAccess).', 'note')
    for k, row in enumerate(rows):
        y: float = top + k * row_height
        svg.text(left - 10, y + 16, row['class'], 'label', 'end')
        x: float = left
        kind: str
        css: str
        for kind, css in (('access', 'bar-b'), ('capability', 'bar-w'), ('other', 'bar-a')):
            if row[kind] == 0:
                continue
            span: float = bar_width * row[kind] / maximum
            svg.rect(x, y + 2, span, 20, css)
            x += span
        svg.text(x + 8, y + 16, f'{row["total"]}  (access {row["access"]}, capability {row["capability"]}, '
                 f'other {row["other"]})', 'num')
    legend_y: float = top + row_height * len(rows) + 18
    for css, words in (('bar-b', 'named detail access classes: the R2 form, kept'),
                       ('bar-w', 'capability mixins: R2 folds them into one ControlStorageAccess'),
                       ('bar-a', 'other classes and functions: each becomes an access class or a public call')):
        svg.rect(16, legend_y - 10, 14, 14, css)
        svg.text(38, legend_y + 1, words, 'note')
        legend_y += 18
    svg.text(16, legend_y + 4, 'Source: the audit\'s analysis.json, coupling.friends (GUI.Forms 6ebed1b4b).', 'note')
    return svg.finish(), {'classes': rows}


def stxlib_areas(analysis: dict) -> tuple[str, dict]:
    scc: dict = analysis['stxlib_sccs'][0]
    labels: list[str] = list(scc['modules'])
    count: int = len(labels)
    index: dict[str, int] = {label: k for k, label in enumerate(labels)}
    weights: list[list[int]] = [[0] * count for _ in labels]
    edge: dict
    for edge in scc['edges']:
        weights[index[edge['a']]][index[edge['b']]] = edge['pairs']
    order, feedback = best_order(labels, weights)
    values: list[list[int]] = [[weights[a][b] for b in order] for a in order]
    extra: list[list[str]] = [[''] * count for _ in labels]
    names: list[str] = [short_area(labels[k]) for k in order]
    off: int = sum(weights[i][j] for i in range(count) for j in range(count) if i != j)
    upward: list[dict] = [{'from': names[i], 'to': names[j], 'pairs': values[i][j]}
                          for i in range(count) for j in range(count) if j > i and values[i][j]]
    notes: list[str] = [
        'Cell: entity pairs between STXlib\'s source areas only (the audit\'s stxlib_sccs; "header-only" is the public',
        'headers with no implementing area). The diagonal is not counted by the audit and shows 0.',
        f'Order: the least weight above the diagonal, computed here as the audit computes it. Above the diagonal: '
        f'{thousands(feedback)} of {thousands(off)} pairs.',
    ]
    text: str = draw_matrix('STXlib\'s seven areas form one cycle', 'Entity pairs among STXlib\'s source areas, from '
                            'the ecosystem audit, in the order with the least upward weight.',
                            Matrix(names, values, extra), notes, count, label_width=120, cell=80)
    return text, {'labels': [short_area(x) for x in labels], 'best_order': names, 'feedback_weight': feedback,
                  'off_diagonal_weight': off, 'upward': upward}


def module_cycles(analysis: dict) -> tuple[str, dict]:
    sccs: list[list[str]] = sorted(analysis['module_graph']['sccs'], key=len, reverse=True)
    core_areas: int = analysis['coupling']['core_areas']
    core_scc: int = len(analysis['coupling']['core_sccs'][0]) if analysis['coupling']['core_sccs'] else 0
    library_modules: int = sum(1 for node in analysis['module_graph']['nodes']
                               if re.match(r'^(stxlib/|stx/|gui_forms/(core|api|controls|surface|host|render|runtime|'
                                           r'platform|audio|plots|abi)(/|$))', node['id']))
    rows: list[tuple[str, int, int]] = []
    for scc in sccs:
        families: list[str] = sorted({member.split('/')[1] if member.startswith('gui_forms/') else member.split('/')[0]
                                      for member in scc})
        name: str = ', '.join(families[:4]) + (f' and {len(families) - 4} more areas' if len(families) > 4 else '')
        rows.append((name, len(scc), library_modules))
    rows.append(('core areas (gui_forms/core/*)', core_scc, core_areas))
    left: int = 330
    bar_width: int = 420
    top: int = 76
    row_height: int = 32
    width: int = left + bar_width + 110
    height: int = top + row_height * len(rows) + 70
    svg: Svg = Svg(width, height, 'Dependency cycles among the library\'s modules',
                   'The strongly connected sets of the module graph among the library\'s own modules, and the set the '
                   'core areas form.')
    svg.text(16, 26, 'Dependency cycles: strongly connected sets', 'title')
    svg.text(16, 44, 'Inside one set every module reaches every other, so none can be built, tested or changed alone.',
             'note')
    for k, (name, size, out_of) in enumerate(rows):
        y: float = top + k * row_height
        svg.text(left - 10, y + 15, name, 'label', 'end')
        svg.rect(left, y + 2, bar_width, 18, 'bar-n')
        svg.rect(left, y + 2, bar_width * size / out_of, 18, 'bar-w')
        svg.text(left + bar_width + 8, y + 15, f'{size} of {out_of}', 'num')
    svg.text(16, top + row_height * len(rows) + 20, 'Bars: the set\'s size out of all the library\'s modules (first '
             'rows) or all core areas (last row). With no new upward reference (R5) no set can grow.', 'note')
    svg.text(16, top + row_height * len(rows) + 36, 'Source: the audit\'s analysis.json, module_graph.sccs and '
             'coupling.core_sccs (GUI.Forms 6ebed1b4b, STXlib ce44834).', 'note')
    digest: dict = {'library_modules': library_modules, 'scc_sizes': [len(scc) for scc in sccs],
                    'core_areas': core_areas, 'core_scc_size': core_scc,
                    'stxlib_scc': sorted(next((scc for scc in sccs if all(m.startswith('stxlib/') for m in scc)), []))}
    return svg.finish(), digest


# ---- claims ------------------------------------------------------------------

CLAIM_ROW: re.Pattern[str] = re.compile(r'^\|\s*([A-Z]{2,5}-[A-Z0-9]+(?:-[0-9]+)?[a-z]?)\s*\|')
STATUS_CELL: re.Pattern[str] = re.compile(r'\|\s*\*{0,2}(CI|INT|REC|PEND|GAP)\*{0,2}\s*\|\s*$')
COUNTS_ROW: re.Pattern[str] = re.compile(r'^\|\s*\*{0,2}(CI|INT|REC|PEND|GAP|Total)\*{0,2}\s*\|\s*(\d+)\s*\|')


def count_claims(document: Path) -> tuple[dict[str, int], dict[str, int], list[str]]:
    """The claim rows of the document by status, the counts its claim-counts
    table states, and the problems found (a duplicate id, a row with no status)."""
    counted: dict[str, int] = {status: 0 for status in STATUSES}
    stated: dict[str, int] = {}
    problems: list[str] = []
    seen: set[str] = set()
    inside: bool = False
    line: str
    for line in document.read_text(encoding='utf-8').splitlines():
        if 'claim-counts:begin' in line:
            inside = True
            continue
        if 'claim-counts:end' in line:
            inside = False
            continue
        if inside:
            match = COUNTS_ROW.match(line.strip())
            if match is not None:
                stated[match.group(1)] = int(match.group(2))
            continue
        row = CLAIM_ROW.match(line.strip())
        if row is None:
            continue
        identifier: str = row.group(1)
        status = STATUS_CELL.search(line.strip())
        if status is None:
            problems.append(f'{identifier}: no status in the last cell')
            continue
        if identifier in seen:
            problems.append(f'{identifier}: duplicate claim id')
        seen.add(identifier)
        counted[status.group(1)] += 1
    counted_total: dict[str, int] = dict(counted)
    counted_total['Total'] = sum(counted.values())
    return counted_total, stated, problems


# ---- main ----------------------------------------------------------------------

def generate(analysis_path: Path, meta_path: Path) -> dict[str, str]:
    raw: bytes = analysis_path.read_bytes()
    analysis: dict = json.loads(raw)
    meta: dict = json.loads(meta_path.read_text(encoding='utf-8')) if meta_path.exists() else {}
    outputs: dict[str, str] = {}
    digest: dict = {
        'generated_by': 'docs/integrity/generate_diagrams.py',
        'input': {'analysis_sha256': hashlib.sha256(raw).hexdigest(), 'audit_meta': meta},
    }
    name: str
    for name, (text, part) in (('layer_map', layer_map(analysis)), ('module_cycles', module_cycles(analysis)),
                               ('six_area_today', six_area_today(analysis)),
                               ('six_area_bounds', six_area_bounds(analysis, HERE / 'required_bounds.toml')),
                               ('friend_bounds', friend_bounds(analysis)), ('stxlib_areas', stxlib_areas(analysis))):
        outputs[f'{name}.svg'] = text
        digest[name] = part
    outputs['audit_digest.json'] = json.dumps(digest, indent=1, sort_keys=True) + '\n'
    return outputs


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--analysis', type=Path, default=DEFAULT_ANALYSIS)
    parser.add_argument('--meta', type=Path, default=DEFAULT_META)
    parser.add_argument('--out', type=Path, default=HERE / DIAGRAMS)
    parser.add_argument('--check', action='store_true', help='write nothing; fail when an output differs')
    parser.add_argument('--claims', action='store_true', help='count STXC.md\'s claims by status')
    args = parser.parse_args(argv)
    if args.claims:
        counted, stated, problems = count_claims(HERE / 'STXC.md')
        print('claims: ' + ', '.join(f'{key} {value}' for key, value in counted.items()))
        for problem in problems:
            print('PROBLEM ' + problem)
        if args.check and (problems or counted != stated):
            print(f'claim-counts table states {stated}; the rows give {counted}')
            return 1
        return 0
    if not args.analysis.exists():
        print(f'generate_diagrams: no audit analysis at {args.analysis} (pass --analysis)')
        return 2
    outputs: dict[str, str] = generate(args.analysis, args.meta)
    if args.check:
        different: list[str] = []
        for name, text in outputs.items():
            path: Path = args.out / name
            if not path.exists() or path.read_text(encoding='utf-8') != text:
                different.append(name)
        for name in different:
            print(f'STALE {args.out / name}')
        print(f'SUMMARY {len(outputs) - len(different)} current, {len(different)} stale')
        return 1 if different else 0
    args.out.mkdir(parents=True, exist_ok=True)
    for name, text in outputs.items():
        (args.out / name).write_text(text, encoding='utf-8')
        print(f'wrote {args.out / name}')
    return 0


if __name__ == '__main__':
    raise SystemExit(main(sys.argv[1:]))
