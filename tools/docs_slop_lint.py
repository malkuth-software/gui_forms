#!/usr/bin/env python3
"""Report documentation written tentatively or sparsely. Report-only: it gates nothing.

    python3 tools/docs_slop_lint.py [--out FINDINGS.md] ROOT [ROOT ...]

Each ROOT is a docs directory (GUI.Forms' docs/, the devkit's docs/). Every Markdown
and reStructuredText page under it is read, apart from generated and excluded trees,
and two kinds of finding are listed per page, most findings first:

- phrasing: hedges and disclaimers in prose ("it is true when", "in principle", "may",
  "currently", "not yet" outside a table, ...), and a page that opens with a
  disclaimer;
- sparseness: few words per heading, headings with one line under them, and a how-to
  page (its title starts with a verb) without a command or code block.

A finding is a place to read, not a verdict: a rule can be stated with "only when", and
"may" is right where a function is permitted to do something. The checker never edits a
page and must never be made a gate; prose is rewritten by a person who reads the page
whole. Code blocks, inline code, link targets and directive options are not read as prose.
"""
from __future__ import annotations

import argparse
import re
import sys
from dataclasses import dataclass, field
from pathlib import Path

# Trees that are generated, excluded from the site, or not documentation pages.
SKIP_PARTS: frozenset[str] = frozenset({
    '_build', 'generated', 'api', 'library', 'reference', 'wiki', 'integrity', '_extra', '_static',
    '_templates', '_ext', 'node_modules',
})
SKIP_NAMES: frozenset[str] = frozenset({'README.md'})

# Phrasing a page uses to hedge or excuse. Each is (rule, pattern); patterns match prose
# with code and links removed, case-insensitively, on word boundaries.
HEDGES: tuple[tuple[str, str], ...] = (
    ('true-when', r'\bit is (?:only )?true when\b|\bthis (?:is|holds) true when\b'),
    ('holds-when', r'\bholds (?:only )?when\b'),
    ('only-when', r'\bonly when\b'),
    ('in-principle', r'\bin principle\b|\bin theory\b'),
    ('aims-to', r'\baims? to\b|\bis meant to\b|\bare meant to\b|\bis intended to\b|\bare intended to\b'),
    ('should', r'\bshould\b'),
    ('may', r'\bmay\b'),
    ('might', r'\bmight\b'),
    ('can-be', r'\bcan be\b'),
    ('excuse', r'\bcurrently\b|\bfor now\b|\bat the moment\b|\bat present\b|\bfor the time being\b'),
    ('not-yet', r'\bnot yet\b|\byet to be\b'),
    ('future', r'\bwill be (?:added|supported|available|fixed)\b|\beventually\b|\bin the future\b|\bplanned\b'),
    ('softener', r'\bgenerally\b|\btypically\b|\busually\b|\bmostly\b|\broughly\b|\bprobably\b|\blikely\b'
                 r'|\btends? to\b|\bseems?\b|\bappears? to\b|\bhopefully\b|\bideally\b'),
    ('attempt', r'\battempts? to\b|\btries to\b|\bbest effort\b'),
    ('experimental', r'\bexperimental\b|\bwork in progress\b|\bproof of concept\b'),
)
HEDGE_RES: tuple[tuple[str, re.Pattern[str]], ...] = tuple((n, re.compile(p, re.I)) for n, p in HEDGES)
DISCLAIM_RE = re.compile(r'\bnot\b|\bno\b|\bonly\b|\bexcept\b|\blimit|\bcaveat|\bunsupported\b|\bdoes not\b', re.I)
TASK_VERBS: frozenset[str] = frozenset(
    'add build make set use write run install create configure consume talk read inspect debug get port '
    'migrate draw move handle choose test package ship deploy embed bind register load save open call '
    'start define declare theme localize sign publish restore keep switch upgrade turn'.split())

FENCE_RE = re.compile(r'^\s*(```|~~~)')
RST_LITERAL_RE = re.compile(r'::\s*$')
HEADING_MD_RE = re.compile(r'^(#{1,6})\s+(.*)$')
RST_UNDERLINE_RE = re.compile(r'^([=\-~^"\'`#*+])\1{2,}\s*$')
INLINE_CODE_RE = re.compile(r'`[^`]*`')
LINK_TARGET_RE = re.compile(r'\]\([^)]*\)|<[^>]+>')
ROLE_RE = re.compile(r'\{[a-z-]+\}|:[a-z-]+:')


@dataclass
class Finding:
    line: int
    rule: str
    text: str


@dataclass
class Page:
    path: Path
    title: str = ''
    words: int = 0
    headings: int = 0
    findings: list[Finding] = field(default_factory=list)


def prose_lines(lines: list[str]) -> list[tuple[int, str, bool]]:
    """(line number, prose text, in a table) for each line outside code and directives."""
    out: list[tuple[int, str, bool]] = []
    fence = False
    literal = False
    for i, raw in enumerate(lines, 1):
        if FENCE_RE.match(raw):
            fence = not fence
            continue
        if fence:
            continue
        if literal:
            if raw.strip() and not raw[:1].isspace():
                literal = False
            else:
                continue
        stripped = raw.strip()
        if stripped.startswith(('.. ', ':', '<!--', '{', '![')) or RST_UNDERLINE_RE.match(stripped):
            if RST_LITERAL_RE.search(raw):
                literal = True
            continue
        if RST_LITERAL_RE.search(raw):
            literal = True
        text = LINK_TARGET_RE.sub(']', INLINE_CODE_RE.sub(' ', raw))
        text = ROLE_RE.sub(' ', text)
        out.append((i, text, stripped.startswith('|')))
    return out


def headings(lines: list[str]) -> list[tuple[int, int, str]]:
    """(line number, level, text) of each heading, Markdown or reStructuredText."""
    found: list[tuple[int, int, str]] = []
    fence = False
    order: list[str] = []
    for i, raw in enumerate(lines, 1):
        if FENCE_RE.match(raw):
            fence = not fence
            continue
        if fence:
            continue
        m = HEADING_MD_RE.match(raw)
        if m:
            found.append((i, len(m.group(1)), m.group(2).strip()))
            continue
        if i >= 2 and RST_UNDERLINE_RE.match(raw) and lines[i - 2].strip() and not RST_UNDERLINE_RE.match(lines[i - 2]):
            mark = raw.strip()[0]
            if mark not in order:
                order.append(mark)
            found.append((i - 1, order.index(mark) + 1, lines[i - 2].strip()))
    return found


def lint(path: Path) -> Page:
    lines = path.read_text(encoding='utf-8', errors='replace').splitlines()
    page = Page(path)
    prose = prose_lines(lines)
    heads = headings(lines)
    page.headings = len(heads)
    page.title = heads[0][2] if heads else path.stem
    page.words = sum(len(t.split()) for _, t, _ in prose)

    for n, text, in_table in prose:
        for rule, rx in HEDGE_RES:
            if rule == 'not-yet' and in_table:
                continue
            m = rx.search(text)
            if m:
                page.findings.append(Finding(n, rule, text.strip()[:160]))

    # A page that opens with a disclaimer: the first prose paragraph after the title.
    first: list[str] = []
    first_line = 0
    started = False
    for n, text, _ in prose:
        if heads and n <= heads[0][0]:
            continue
        if not text.strip():
            if started:
                break
            continue
        if HEADING_MD_RE.match(lines[n - 1]):
            break
        started = True
        first_line = first_line or n
        first.append(text)
    opening = ' '.join(first)
    if opening and len(DISCLAIM_RE.findall(opening)) >= 3:
        page.findings.append(Finding(first_line, 'opens-with-disclaimer', opening.strip()[:160]))
    if any(lines[i].lstrip().startswith(('```{note}', '```{warning}', '.. note::', '.. warning::'))
           for i in range((heads[0][0] if heads else 0), min(len(lines), (heads[0][0] if heads else 0) + 4))):
        page.findings.append(Finding(heads[0][0] if heads else 1, 'opens-with-disclaimer', 'an admonition opens the page'))

    # Sparseness.
    if page.headings and page.words / page.headings < 60:
        page.findings.append(Finding(1, 'sparse-page', f'{page.words} words under {page.headings} headings'))
    for k, (n, _, text) in enumerate(heads):
        end = heads[k + 1][0] if k + 1 < len(heads) else len(lines) + 1
        body = [ln for ln in lines[n:end - 1] if ln.strip() and not RST_UNDERLINE_RE.match(ln.strip())]
        if k + 1 < len(heads) and heads[k + 1][1] > heads[k][1]:
            continue                      # a heading whose content is its subsections
        if len(body) <= 1:
            page.findings.append(Finding(n, 'thin-heading', f'"{text}": {len(body)} line under it'))
    first_word = re.sub(r'[^a-z]', '', page.title.split(' ')[0].lower()) if page.title else ''
    has_code = any(FENCE_RE.match(ln) or RST_LITERAL_RE.search(ln) for ln in lines)
    if first_word in TASK_VERBS and not has_code:
        page.findings.append(Finding(1, 'how-to-without-code', f'"{page.title}" has no command or code block'))
    return page


def pages(root: Path) -> list[Path]:
    out: list[Path] = []
    for p in sorted(root.rglob('*')):
        if p.suffix not in ('.md', '.rst') or p.name in SKIP_NAMES:
            continue
        if SKIP_PARTS & set(p.relative_to(root).parts[:-1]):
            continue
        out.append(p)
    return out


def report(results: list[tuple[Path, Page]]) -> str:
    flagged = [(root, pg) for root, pg in results if pg.findings]
    flagged.sort(key=lambda rp: (-len(rp[1].findings), str(rp[1].path)))
    rules: dict[str, int] = {}
    for _, pg in flagged:
        for f in pg.findings:
            rules[f.rule] = rules.get(f.rule, 0) + 1
    out = ['# Docs slop lint findings', '',
           f'{len(results)} pages read, {len(flagged)} with findings. Report-only: each finding is a place '
           'to read the page whole, not a rule to satisfy.', '',
           '| Rule | Findings |', '|---|---:|']
    out += [f'| {r} | {n} |' for r, n in sorted(rules.items(), key=lambda kv: -kv[1])]
    out += ['', '| Page | Words | Headings | Findings |', '|---|---:|---:|---:|']
    for root, pg in flagged:
        out.append(f'| {root.parent.name}/{root.name}/{pg.path.relative_to(root)} | {pg.words} | {pg.headings} | {len(pg.findings)} |')
    for root, pg in flagged:
        out += ['', f'## {root.parent.name}/{root.name}/{pg.path.relative_to(root)}', '']
        for f in pg.findings:
            out.append(f'- {f.line}: **{f.rule}**: {f.text}')
    return '\n'.join(out) + '\n'


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('roots', nargs='+', type=Path)
    ap.add_argument('--out', type=Path)
    a = ap.parse_args()
    results = [(root.resolve(), lint(p)) for root in a.roots for p in pages(root.resolve())]
    text = report(results)
    if a.out:
        a.out.write_text(text, encoding='utf-8')
    else:
        sys.stdout.write(text)
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
