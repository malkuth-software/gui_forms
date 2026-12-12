"""Index potential ownership work. Counts are lexical sites, never rewrite permissions."""
from collections import Counter
import csv
from pathlib import Path
import re
import sys

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tools"))
from check_call_outs import mask, EXTENSIONS

rules = {
    "lock_identity": r"\.\s*lock\s*\(\s*\)\s*\.\s*get\s*\(\s*\)\s*(?=[!=]=)",
    "lock_extract": r"\.\s*lock\s*\(\s*\)\s*\.\s*get\s*\(\s*\)",
    "lock_review": r"\.\s*lock\s*\(\s*\)",
    "parent_call": r"(?:\.|->)\s*parent\s*\(\s*\)",
    "control_owner": r"\bControl\s*::\s*Ptr\b",
    "control_weak": r"\bControl\s*::\s*WeakPtr\b",
    "shared": r"\bstd\s*::\s*shared_ptr\s*<",
    "weak": r"\bstd\s*::\s*weak_ptr\s*<",
    "borrowed": r"\bBorrowed(?:Span|MutableSpan|Text|Pointer)\b",
    "span": r"\bstd\s*::\s*span\s*<",
    "get": r"\.\s*get\s*\(\s*\)",
}
pattern = re.compile("|".join(f"(?P<{key}>{expr})" for key, expr in rules.items()))
counts = Counter()
files = set()
writer = csv.writer(sys.stdout)
writer.writerow(["path", "line", "kind", "source"])
for folder in ("include/gui_forms", "src"):
    for path in sorted((root / folder).rglob("*")):
        if path.suffix not in EXTENSIONS or not path.is_file():
            continue
        source = path.read_text(encoding="utf-8-sig")
        lines = source.split("\n")
        masked = mask(source)
        prior, line = 0, 1
        for site in pattern.finditer(masked):
            line += masked.count("\n", prior, site.start())
            prior = site.start()
            counts[site.lastgroup] += 1
            files.add(path)
            writer.writerow([path.relative_to(root), line, site.lastgroup, lines[line-1].strip()])
print(len(files), "matched files", dict(counts), file=sys.stderr)
