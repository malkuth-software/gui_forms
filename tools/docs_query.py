#!/usr/bin/env python3
"""Query GUI.Forms' documentation: the sections of docs/ that answer some words.

Reads the documentation's sources as they stand (the MyST pages and the
generated API pages, the same files Sphinx builds, without the paths
docs/conf.py excludes) and returns the matching sections ranked, each with
its page, heading, file:line and text. Standard library only; no Sphinx.

    python3 tools/docs_query.py scroll copy viewport
    python3 tools/docs_query.py --limit 3 --full "first frame ceiling"
    python3 tools/docs_query.py --json notify_presented

docs/dev/tools-docs-query.md describes it.
"""
from __future__ import annotations

import argparse
import ast
import fnmatch
import json
import math
import re
import sys
from dataclasses import dataclass, field
from pathlib import Path

ROOT: Path = Path(__file__).resolve().parents[1]
DOCS: Path = ROOT / "docs"

SOURCE_SUFFIXES: tuple[str, ...] = (".md", ".rst")
# Words too common in the docs to rank by.
STOPWORDS: frozenset[str] = frozenset(
    "a an and are as at be by does for from how in is it its of on or that the this to what when where which "
    "who why with".split()
)
# An RST title's adornment: one punctuation character repeated.
RST_ADORNMENT = re.compile(r"^([=\-~^\"'`#*+:.<>_])\1{2,}\s*$")
MD_HEADING = re.compile(r"^(#{1,6})\s+(.*?)\s*#*\s*$")
MD_FENCE = re.compile(r"^\s*(`{3,}|~{3,})")
WORD = re.compile(r"[a-z0-9_:]+")

# Ranking weights: a term in a heading counts as this many in the body.
HEADING_WEIGHT: float = 4.0
TITLE_WEIGHT: float = 1.5
PHRASE_BONUS: float = 2.0
BM25_K1: float = 1.2
BM25_B: float = 0.75


@dataclass
class Section:
    """One heading's section of one page."""

    path: str
    title: str
    heading: str
    first_line: int
    last_line: int
    text: str
    lowered: str = field(default="", repr=False)
    heading_lowered: str = field(default="", repr=False)
    title_lowered: str = field(default="", repr=False)


@dataclass
class Hit:
    section: Section
    score: float


def read_exclusions(docs: Path) -> list[str]:
    """docs/conf.py's exclude_patterns, read without running conf.py."""
    conf = docs / "conf.py"
    if not conf.is_file():
        return []
    tree = ast.parse(conf.read_text(encoding="utf-8"))
    for node in tree.body:
        if isinstance(node, ast.Assign):
            for target in node.targets:
                if isinstance(target, ast.Name) and target.id == "exclude_patterns":
                    value = ast.literal_eval(node.value)
                    return [str(item) for item in value]
    return []


def excluded(relative: str, patterns: list[str]) -> bool:
    """Whether Sphinx leaves `relative` (posix, under docs/) out of the build."""
    for pattern in patterns:
        if pattern.endswith("/**"):
            prefix = pattern[:-3]
            if relative == prefix or relative.startswith(prefix + "/"):
                return True
        elif relative == pattern or fnmatch.fnmatchcase(relative, pattern):
            return True
        elif relative.split("/")[0] == pattern:
            return True
    return False


def source_files(docs: Path, patterns: list[str]) -> list[Path]:
    files: list[Path] = []
    for path in sorted(docs.rglob("*")):
        if path.suffix not in SOURCE_SUFFIXES or not path.is_file():
            continue
        if excluded(path.relative_to(docs).as_posix(), patterns):
            continue
        files.append(path)
    return files


def md_headings(lines: list[str]) -> list[tuple[int, str]]:
    """(index, heading) for each MyST heading outside fenced blocks."""
    headings: list[tuple[int, str]] = []
    fence = ""
    for index, line in enumerate(lines):
        opened = MD_FENCE.match(line)
        if opened:
            marker = opened.group(1)
            if not fence:
                fence = marker[0] * len(marker)
            elif line.strip().startswith(fence) and line.strip().strip(fence[0]) == "":
                fence = ""
            continue
        if fence:
            continue
        match = MD_HEADING.match(line)
        if match:
            headings.append((index, match.group(2)))
    return headings


def rst_headings(lines: list[str]) -> list[tuple[int, str]]:
    """(index, title) for each RST section title (underlined, or over- and underlined)."""
    headings: list[tuple[int, str]] = []
    index = 0
    while index + 1 < len(lines):
        title = lines[index].rstrip()
        under = lines[index + 1].rstrip()
        stripped = title.strip()
        if (stripped and not RST_ADORNMENT.match(title) and not title.startswith((" ", "\t", "..", "*", "-"))
                and RST_ADORNMENT.match(under) and len(under.strip()) >= len(stripped)):
            headings.append((index, stripped))
            index += 2
            continue
        index += 1
    return headings


def split_sections(relative: str, text: str) -> list[Section]:
    lines = text.splitlines()
    headings = md_headings(lines) if relative.endswith(".md") else rst_headings(lines)
    title = headings[0][1] if headings else Path(relative).stem
    sections: list[Section] = []
    if not headings:
        headings = [(0, title)]
    elif headings[0][0] > 0 and "\n".join(lines[: headings[0][0]]).strip():
        # Text before the first heading belongs to the page.
        headings = [(0, title)] + headings
    for position, (start, heading) in enumerate(headings):
        end = headings[position + 1][0] if position + 1 < len(headings) else len(lines)
        body = "\n".join(lines[start:end]).strip("\n")
        sections.append(Section(relative, title, heading, start + 1, max(start + 1, end), body))
    return sections


def load_sections(docs: Path) -> list[Section]:
    patterns = read_exclusions(docs)
    sections: list[Section] = []
    repository = docs.parent
    for path in source_files(docs, patterns):
        try:
            relative = path.relative_to(repository).as_posix()
        except ValueError:
            relative = path.as_posix()
        text = path.read_text(encoding="utf-8", errors="replace")
        for section in split_sections(relative, text):
            section.lowered = section.text.lower()
            section.heading_lowered = section.heading.lower()
            section.title_lowered = section.title.lower()
            sections.append(section)
    return sections


def query_terms(words: list[str]) -> list[str]:
    terms: list[str] = []
    for word in WORD.findall(" ".join(words).lower()):
        if word not in STOPWORDS and word not in terms:
            terms.append(word)
    return terms


def rank(sections: list[Section], words: list[str], limit: int) -> list[Hit]:
    """BM25 over sections, a term counted by substring, with heading, title and phrase boosts."""
    terms = query_terms(words)
    if not terms or not sections:
        return []
    count = len(sections)
    average = sum(len(section.lowered) for section in sections) / count or 1.0
    frequency: dict[str, int] = {}
    for term in terms:
        frequency[term] = sum(1 for section in sections if term in section.lowered)
    phrase = " ".join(WORD.findall(" ".join(words).lower()))
    hits: list[Hit] = []
    for section in sections:
        score = 0.0
        length = len(section.lowered) or 1
        for term in terms:
            found = section.lowered.count(term)
            if not found:
                continue
            weight = float(found)
            if term in section.heading_lowered:
                weight += HEADING_WEIGHT
            if term in section.title_lowered:
                weight += TITLE_WEIGHT
            idf = math.log(1.0 + (count - frequency[term] + 0.5) / (frequency[term] + 0.5))
            score += idf * weight * (BM25_K1 + 1.0) / (weight + BM25_K1 * (1.0 - BM25_B + BM25_B * length / average))
        if score <= 0.0:
            continue
        if len(terms) > 1 and phrase and phrase in section.lowered:
            score *= PHRASE_BONUS
        hits.append(Hit(section, score))
    hits.sort(key=sort_key)
    return hits[:limit]


def sort_key(hit: Hit) -> tuple[float, str, int]:
    return (-hit.score, hit.section.path, hit.section.first_line)


def snippet(section: Section, terms: list[str], lines: int) -> list[str]:
    """The section's lines that hold a term (with their numbers), at most `lines` of them."""
    picked: list[str] = []
    for offset, line in enumerate(section.text.splitlines()):
        lowered = line.lower()
        if any(term in lowered for term in terms):
            picked.append(f"{section.first_line + offset}: {line.strip()}")
            if len(picked) >= lines:
                break
    return picked


def render(hits: list[Hit], words: list[str], full: bool, lines: int) -> str:
    terms = query_terms(words)
    out: list[str] = []
    for hit in hits:
        section = hit.section
        heading = section.heading if section.heading == section.title else f"{section.title} > {section.heading}"
        out.append(f"{section.path}:{section.first_line}-{section.last_line}  {heading}  ({hit.score:.2f})")
        body = section.text.splitlines() if full else snippet(section, terms, lines)
        out.extend(f"    {line}" for line in body)
        out.append("")
    return "\n".join(out)


def as_json(hits: list[Hit]) -> str:
    return json.dumps([
        {
            "path": hit.section.path,
            "title": hit.section.title,
            "heading": hit.section.heading,
            "first_line": hit.section.first_line,
            "last_line": hit.section.last_line,
            "score": round(hit.score, 4),
            "text": hit.section.text,
        }
        for hit in hits
    ], indent=2)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Return the sections of docs/ that match some words, ranked.")
    parser.add_argument("words", nargs="+", help="words or a question")
    parser.add_argument("--limit", type=int, default=5, help="sections to return (default 5)")
    parser.add_argument("--full", action="store_true", help="print each section's whole text")
    parser.add_argument("--lines", type=int, default=6, help="matching lines shown per section without --full")
    parser.add_argument("--json", action="store_true", help="print the sections as JSON")
    parser.add_argument("--docs", type=Path, default=DOCS, help="the docs directory (default: this repository's)")
    arguments = parser.parse_args(argv)
    hits = rank(load_sections(arguments.docs), arguments.words, max(1, arguments.limit))
    if arguments.json:
        print(as_json(hits))
    elif hits:
        print(render(hits, arguments.words, arguments.full, max(1, arguments.lines)))
    else:
        print("No section of the documentation matches.", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
