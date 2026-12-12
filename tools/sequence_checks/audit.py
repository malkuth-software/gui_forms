#!/usr/bin/env python3
"""Read-only census and lint for internal sequence storage in GUI.Forms."""

from __future__ import annotations

import argparse
from collections import defaultdict
from dataclasses import dataclass
import json
from pathlib import Path
import re
import sys


SOURCE_SUFFIXES = {".h", ".hh", ".hpp", ".c", ".cc", ".cpp", ".cxx", ".mm"}
IDENTIFIER = re.compile(r"[A-Za-z_]\w*")
TOKEN = re.compile(r"::|->|[A-Za-z_]\w*|[^\s]")
GENERATED_TABLE_NAME = re.compile(r"(?:^|_)(?:generated_)?(?:tables?|lookup_tables?)(?:_|\.|$)", re.IGNORECASE)


def blank_literals_and_comments(source: str) -> str:
    """Replace comments and literals by spaces while preserving offsets/lines."""
    result = list(source)
    index = 0
    length = len(source)

    def blank(start: int, end: int) -> None:
        for position in range(start, end):
            if result[position] != "\n":
                result[position] = " "

    while index < length:
        if source.startswith("//", index):
            end = source.find("\n", index)
            if end < 0:
                end = length
            blank(index, end)
            index = end
            continue
        if source.startswith("/*", index):
            end = source.find("*/", index + 2)
            end = length if end < 0 else end + 2
            blank(index, end)
            index = end
            continue
        raw_start = index
        while raw_start < length and source[raw_start] in "uUL8":
            raw_start += 1
        if source.startswith('R"', raw_start):
            delimiter_end = source.find("(", raw_start + 2)
            if delimiter_end >= 0:
                delimiter = source[raw_start + 2:delimiter_end]
                terminator = ")" + delimiter + '"'
                raw_end = source.find(terminator, delimiter_end + 1)
                raw_end = length if raw_end < 0 else raw_end + len(terminator)
                blank(index, raw_end)
                index = raw_end
                continue
        if source[index] == "'" and index > 0 and index + 1 < length and source[index + 1].isalnum():
            number_start = index - 1
            while number_start >= 0 and (source[number_start].isalnum() or source[number_start] in "_."):
                number_start -= 1
            if number_start + 1 < index and source[number_start + 1].isdigit():
                index += 1
                continue
        if source[index] in ('"', "'"):
            quote = source[index]
            end = index + 1
            while end < length:
                if source[end] == "\\":
                    end += 2
                    continue
                if source[end] == quote:
                    end += 1
                    break
                end += 1
            blank(index, min(end, length))
            index = min(end, length)
            continue
        index += 1
    return "".join(result)


@dataclass(frozen=True)
class Token:
    text: str
    start: int
    end: int
    scope: int


@dataclass(frozen=True)
class Scope:
    parent: int | None
    start_token: int
    end_token: int


@dataclass(frozen=True)
class Declaration:
    name: str
    family: str
    type_text: str
    line: int
    offset: int
    scope: int
    storage: str = "owned"
    function_return: bool = False


DECLARATION_PATTERNS = (
    ("stx", re.compile(r"\bstx\s*::\s*(?:Array|Vector|Buffer|ShapedArray|Bounded|Chunked)\s*<(?P<arguments>[^;{}]+)>\s*(?P<indirection>(?:const\s+|volatile\s+)*(?:[*&]{1,2}\s*(?:const\s+|volatile\s+)?)*)(?P<name>[A-Za-z_]\w*)\b")),
    ("lending", re.compile(r"\b(?:[A-Za-z_]\w*\s*::\s*)*LendingVector\s*<(?P<arguments>[^;{}]+)>\s*(?P<indirection>(?:const\s+|volatile\s+)*(?:[*&]{1,2}\s*(?:const\s+|volatile\s+)?)*)(?P<name>[A-Za-z_]\w*)\b")),
    ("counted", re.compile(r"\b(?:[A-Za-z_]\w*\s*::\s*)*Counted(?:Vector|Array)\s*<(?P<arguments>[^;{}]+)>\s*(?P<indirection>(?:const\s+|volatile\s+)*(?:[*&]{1,2}\s*(?:const\s+|volatile\s+)?)*)(?P<name>[A-Za-z_]\w*)\b")),
    ("std_array", re.compile(r"\bstd\s*::\s*array\s*<(?P<arguments>[^;{}]+)>\s*(?P<indirection>(?:const\s+|volatile\s+)*(?:[*&]{1,2}\s*(?:const\s+|volatile\s+)?)*)(?P<name>[A-Za-z_]\w*)\b")),
    ("std_vector", re.compile(r"\bstd\s*::\s*vector\s*<(?P<arguments>[^;{}]+)>\s*(?P<indirection>(?:const\s+|volatile\s+)*(?:[*&]{1,2}\s*(?:const\s+|volatile\s+)?)*)(?P<name>[A-Za-z_]\w*)\b")),
)
RAW_ALLOCATION = re.compile(r"\bnew\s+(?:\([^)]*\)\s*)?[A-Za-z_]\w*(?:::\w+)*(?:\s*<[^;{}()]*>)?(?:\s*\[[^\]]*\])?")
RAW_ALLOCATION_CALL = re.compile(
    r"\b(?:(?:::)?operator\s+new(?:\s*\[\s*\])?|malloc|calloc|realloc|aligned_alloc)\s*\(")
SHADOW_DECLARATION = re.compile(
    r"\b(?:const\s+)?(?:unsigned\s+|signed\s+|long\s+|short\s+)*(?:void|bool|char|wchar_t|char8_t|"
    r"char16_t|char32_t|int|float|double|size_t|std::size_t|[A-Z]\w*(?:::\w+)*)(?:\s*[*&]\s*|\s+)"
    r"(?P<name>[A-Za-z_]\w*)\b")


def tokenize(masked: str) -> tuple[list[Token], list[Scope], list[int]]:
    raw_tokens = list(TOKEN.finditer(masked))
    scope_stack = [0]
    scopes: list[Scope] = [Scope(None, 0, len(raw_tokens) - 1)]
    token_scopes: list[int] = []
    tokens: list[Token] = []
    brace_pairs: dict[int, int] = {}
    scope_for_open: dict[int, int] = {}
    brace_stack: list[int] = []
    for token_index, match in enumerate(raw_tokens):
        spelling = match.group(0)
        if spelling == "}":
            if len(scope_stack) > 1:
                scope_id = scope_stack.pop()
                old = scopes[scope_id]
                scopes[scope_id] = Scope(old.parent, old.start_token, token_index)
            token_scopes.append(scope_stack[-1])
            tokens.append(Token(spelling, match.start(), match.end(), scope_stack[-1]))
            if brace_stack:
                brace_pairs[brace_stack.pop()] = token_index
            continue
        if spelling == "{":
            token_scopes.append(scope_stack[-1])
            tokens.append(Token(spelling, match.start(), match.end(), scope_stack[-1]))
            scope_id = len(scopes)
            scopes.append(Scope(scope_stack[-1], token_index, len(raw_tokens) - 1))
            scope_stack.append(scope_id)
            scope_for_open[token_index] = scope_id
            brace_stack.append(token_index)
            continue
        token_scopes.append(scope_stack[-1])
        tokens.append(Token(spelling, match.start(), match.end(), scope_stack[-1]))
    for open_index, close_index in brace_pairs.items():
        open_scope = scope_for_open[open_index]
        old = scopes[open_scope]
        scopes[open_scope] = Scope(old.parent, open_index, close_index)
    return tokens, scopes, token_scopes


def scope_at_offset(offset: int, tokens: list[Token], scopes: list[Scope]) -> int:
    selected = 0
    for scope_id in range(1, len(scopes)):
        scope = scopes[scope_id]
        if scope.start_token >= len(tokens):
            continue
        left = tokens[scope.start_token].start
        right = tokens[scope.end_token].end if scope.end_token < len(tokens) else left
        if left <= offset <= right:
            selected = scope_id
    return selected


def is_ancestor(ancestor: int, descendant: int, scopes: list[Scope]) -> bool:
    current: int | None = descendant
    while current is not None:
        if current == ancestor:
            return True
        current = scopes[current].parent
    return False


def declarations_in(source: str, masked: str, tokens: list[Token], scopes: list[Scope]) -> list[Declaration]:
    line_starts = [0]
    line_starts.extend(index + 1 for index, character in enumerate(source) if character == "\n")
    result: list[Declaration] = []
    occupied: set[tuple[int, str]] = set()
    typed_matches: list[tuple[str, re.Match[str]]] = []
    for family, pattern in DECLARATION_PATTERNS:
        typed_matches.extend((family, match) for match in pattern.finditer(masked))
    for family, match in typed_matches:
        nested = any(other is not match and other.start("arguments") <= match.start() < other.end("arguments")
                     for _, other in typed_matches)
        if nested:
            continue
        name = match.group("name")
        scope_id = scope_at_offset(match.start(), tokens, scopes)
        selected_family = family
        if family == "std_vector" and "CountedAllocator" in match.group(0):
            selected_family = "counted"
        key = (match.start(), name)
        if key in occupied:
            continue
        occupied.add(key)
        line = 1
        while line < len(line_starts) and line_starts[line] <= match.start():
            line += 1
        indirection = match.group("indirection")
        storage = "reference" if "&" in indirection else "pointer" if "*" in indirection else "owned"
        function_return = obvious_function_return(match, tokens, scopes, scope_id)
        result.append(Declaration(name, selected_family, match.group(0), line, match.start(), scope_id,
                                  storage, function_return))
    result.sort(key=lambda declaration: declaration.offset)
    return result


def obvious_function_return(match: re.Match[str], tokens: list[Token], scopes: list[Scope], scope_id: int) -> bool:
    name_offset = match.start("name")
    name_index = next((index for index, token in enumerate(tokens) if token.start == name_offset), None)
    if name_index is None or name_index + 1 >= len(tokens) or tokens[name_index + 1].text != "(":
        return False
    close = matching_token(tokens, name_index + 1, "(", ")")
    if close is None or close + 1 >= len(tokens):
        return False
    following = tokens[close + 1].text
    if following == "{":
        return True
    empty_parameters = close == name_index + 2
    if following == ";" and (scope_depth(scope_id, scopes) <= 1 or empty_parameters):
        return True
    return False


def shadow_declarations_in(masked: str, tokens: list[Token], scopes: list[Scope]) -> list[Declaration]:
    result: list[Declaration] = []
    for match in SHADOW_DECLARATION.finditer(masked):
        name = match.group("name")
        scope_id = scope_at_offset(match.start(), tokens, scopes)
        result.append(Declaration(name, "other", match.group(0), 0, match.start(), scope_id))
    return result


def resolve_declaration(name: str, scope_id: int, offset: int,
                        declarations: list[Declaration], scopes: list[Scope]) -> Declaration | None:
    candidates = [declaration for declaration in declarations
                  if declaration.name == name and declaration.offset < offset and
                  is_ancestor(declaration.scope, scope_id, scopes)]
    if not candidates:
        return None
    candidates.sort(key=lambda declaration: (scope_depth(declaration.scope, scopes), declaration.offset), reverse=True)
    return candidates[0]


def scope_depth(scope_id: int, scopes: list[Scope]) -> int:
    depth = 0
    current = scopes[scope_id].parent
    while current is not None:
        depth += 1
        current = scopes[current].parent
    return depth


def owner_uses(tokens: list[Token], declarations: list[Declaration], scopes: list[Scope]) -> dict[int, list[int]]:
    uses: dict[int, list[int]] = defaultdict(list)
    by_name: dict[str, list[Declaration]] = defaultdict(list)
    for declaration in declarations:
        by_name[declaration.name].append(declaration)
    for token_index, token in enumerate(tokens):
        if not IDENTIFIER.fullmatch(token.text) or token.text not in by_name:
            continue
        if token_index > 0 and tokens[token_index - 1].text in {".", "->"}:
            continue
        selected = resolve_declaration(token.text, token.scope, token.start, by_name[token.text], scopes)
        if selected is not None:
            uses[id(selected)].append(token_index)
    return uses


def analyze_text(path: str, source: str) -> dict[str, object]:
    masked = blank_literals_and_comments(source)
    tokens, scopes, _ = tokenize(masked)
    declarations = declarations_in(source, masked, tokens, scopes)
    all_declarations = declarations + shadow_declarations_in(masked, tokens, scopes)
    uses = owner_uses(tokens, all_declarations, scopes)
    findings: list[dict[str, object]] = []
    loops: list[dict[str, object]] = []
    for declaration in declarations:
        if declaration.family != "stx":
            continue
        for token_index in uses[id(declaration)]:
            token = tokens[token_index]
            next_text = tokens[token_index + 1].text if token_index + 1 < len(tokens) else ""
            if next_text == "[":
                findings.append({"kind": "computed_subscript", "name": declaration.name,
                                 "line": source.count("\n", 0, token.start) + 1, "path": path})
            if next_text == "." and token_index + 2 < len(tokens) and tokens[token_index + 2].text == "elements":
                findings.append({"kind": "direct_elements", "name": declaration.name,
                                 "line": source.count("\n", 0, token.start) + 1, "path": path})
            if next_text == "->" and token_index + 2 < len(tokens) and tokens[token_index + 2].text == "elements":
                findings.append({"kind": "direct_elements", "name": declaration.name,
                                 "line": source.count("\n", 0, token.start) + 1, "path": path})
            if (next_text == ")" and token_index + 3 < len(tokens) and tokens[token_index + 2].text == "." and
                    tokens[token_index + 3].text == "elements"):
                findings.append({"kind": "direct_elements", "name": declaration.name,
                                 "line": source.count("\n", 0, token.start) + 1, "path": path})
    for token_index, token in enumerate(tokens):
        if token.text != "for" or token_index + 1 >= len(tokens) or tokens[token_index + 1].text != "(":
            continue
        close = matching_token(tokens, token_index + 1, "(", ")")
        if close is None:
            continue
        body_start = close + 1
        body_end = body_start
        if body_start < len(tokens) and tokens[body_start].text == "{":
            body_end = matching_token(tokens, body_start, "{", "}") or body_start
        else:
            while body_end < len(tokens) and tokens[body_end].text != ";":
                body_end += 1
        if body_end <= body_start:
            continue
        loop_names: dict[str, Declaration] = {}
        for body_index in range(token_index, body_end + 1):
            body_token = tokens[body_index]
            candidates = [declaration for declaration in declarations if declaration.name == body_token.text]
            declaration = resolve_declaration(body_token.text, body_token.scope, body_token.start,
                                               candidates, scopes) if candidates else None
            if declaration is not None:
                loop_names[declaration.name] = declaration
        for declaration in loop_names.values():
            loops.append({"name": declaration.name, "family": declaration.family,
                          "line": source.count("\n", 0, token.start) + 1, "path": path})
    line_by_offset = lambda offset: source.count("\n", 0, offset) + 1
    declarations_json = [{"path": path, "name": declaration.name, "family": declaration.family,
                          "type": declaration.type_text.strip(), "line": declaration.line,
                          "storage": declaration.storage, "function_return": declaration.function_return}
                         for declaration in declarations]
    raw_allocations = [{"path": path, "line": line_by_offset(match.start()), "kind": "new-expression",
                        "text": match.group(0)} for match in RAW_ALLOCATION.finditer(masked)]
    raw_allocations.extend({"path": path, "line": line_by_offset(match.start()), "kind": "allocation-call",
                            "text": match.group(0)} for match in RAW_ALLOCATION_CALL.finditer(masked))
    generated_marker = has_generated_marker(source[:4096])
    path_parts = {part.lower() for part in Path(path).parts}
    generated_path = bool(path_parts & {"generated", "tables"})
    generated_table = generated_marker or generated_path or bool(GENERATED_TABLE_NAME.search(Path(path).name))
    return {"declarations": declarations_json, "loops": loops, "findings": findings,
            "raw_allocations": raw_allocations, "generated_table": generated_table}


def has_generated_marker(source_prefix: str) -> bool:
    marker = re.compile(r"\b(?:auto[- ]generated|generated by|do not edit: generated|generated table)\b",
                        re.IGNORECASE)
    for line in source_prefix.splitlines()[:40]:
        stripped = line.lstrip()
        if stripped.startswith(("//", "/*", "*", "#")) and marker.search(stripped):
            return True
    return False


def matching_token(tokens: list[Token], start: int, opening: str, closing: str) -> int | None:
    depth = 0
    for index in range(start, len(tokens)):
        if tokens[index].text == opening:
            depth += 1
        elif tokens[index].text == closing:
            depth -= 1
            if depth == 0:
                return index
    return None


def audit_tree(root: Path) -> dict[str, object]:
    rows: list[dict[str, object]] = []
    source_root = root / "src"
    for path in sorted(source_root.rglob("*")):
        if not path.is_file() or path.suffix not in SOURCE_SUFFIXES:
            continue
        relative = path.relative_to(root).as_posix()
        rows.append(analyze_text(relative, path.read_text(encoding="utf-8", errors="replace")))
    subsystem: dict[str, dict[str, int]] = defaultdict(lambda: defaultdict(int))
    declarations: list[dict[str, object]] = []
    loops: list[dict[str, object]] = []
    findings: list[dict[str, object]] = []
    allocations: list[dict[str, object]] = []
    generated_paths: set[str] = set()
    for row in rows:
        if row["generated_table"]:
            for declaration in row["declarations"]:
                generated_paths.add(str(declaration["path"]))
        for declaration in row["declarations"]:
            top = str(declaration["path"]).split("/")[1]
            subsystem[top][str(declaration["family"])] += 1
            declarations.append(declaration)
        for loop in row["loops"]:
            top = str(loop["path"]).split("/")[1]
            subsystem[top]["loop_candidates"] += 1
            loops.append(loop)
        findings.extend(row["findings"])
        for allocation in row["raw_allocations"]:
            top = str(allocation["path"]).split("/")[1]
            subsystem[top]["raw_allocations"] += 1
            allocations.append(allocation)
    migration_candidates = select_migration_candidates(declarations, generated_paths)
    batches = make_ten_edit_batches(migration_candidates)
    summary = {name: dict(sorted(counts.items())) for name, counts in sorted(subsystem.items())}
    return {"summary": summary, "declarations": declarations, "loop_candidates": loops,
            "raw_allocations": allocations, "lint_findings": findings,
            "migration_candidates": migration_candidates, "ten_edit_batches": batches}


def select_migration_candidates(declarations: list[dict[str, object]],
                                generated_paths: set[str]) -> list[dict[str, object]]:
    candidates = [declaration for declaration in declarations
                  if declaration["family"] != "stx" and declaration["path"] not in generated_paths and
                  declaration["storage"] == "owned" and not declaration["function_return"]]
    return candidates


def make_ten_edit_batches(candidates: list[dict[str, object]]) -> dict[str, list[list[dict[str, object]]]]:
    batches: dict[str, list[list[dict[str, object]]]] = defaultdict(list)
    for declaration in candidates:
        top = str(declaration["path"]).split("/")[1]
        if not batches[top] or len(batches[top][-1]) == 10:
            batches[top].append([])
        batches[top][-1].append(declaration)
    return dict(batches)


def self_test() -> None:
    fixture = r'''// std::vector<False> comment;
const char* text = "stx::Vector<int> fake;";
const char* raw_text = R"tag(std::vector<int> also_fake;)tag";
const char quote = 'c';
std::vector<int> make_values();
void first() {
    std::vector<int> values{};
    std::vector<int>& values_reference = values;
    std::vector<int>* values_pointer = &values;
    std::vector<stx::Buffer<double>> layers{};
    stx::Vector<int> owner(4);
    stx::Buffer<int> buffer(4);
    stx::ShapedArray<int, stx::Placement::local, 2, 2> shape{};
    std::vector<int, gui_forms::detail::CountedAllocator<int>> counted{};
    gui_forms::detail::LendingVector<int> borrowed{};
    CountedArray<float> counted_alias{};
    std::array<int, 0xA'B> hex_values{};
    stx::Array<int, 3> dashes{};
    stroke.dashes[index] = 0;
    for (int index = 0; index < 4; ++index) {
        owner[index] = index;
        values[index] = owner[index];
    }
    owner.elements[0] = 1;
    { int owner = 0; owner[2] = 7; }
    (*buffer).elements[0] = 3;
    int* raw = new int[4];
    stx::Bounded<int, 4> fixed{};
    stx::Chunked<int> stream{};
}
void second() {
    std::array<int, 1'000> owner{};
    for (int index = 0; index < 3; ++index) { owner[index] = index; }
}
'''
    result = analyze_text("src/fixture/test.cpp", fixture)
    declared = {(row["family"], row["name"]) for row in result["declarations"]}
    assert declared == {
        ("std_vector", "values"), ("std_vector", "values_reference"), ("std_vector", "values_pointer"),
        ("std_vector", "layers"), ("std_vector", "make_values"), ("stx", "owner"),
        ("std_array", "owner"), ("stx", "buffer"),
        ("stx", "shape"), ("counted", "counted"), ("lending", "borrowed"), ("counted", "counted_alias"),
        ("std_array", "hex_values"), ("stx", "dashes"), ("stx", "fixed"), ("stx", "stream"),
    }, declared
    finding_pairs = {(row["kind"], row["name"]) for row in result["findings"]}
    assert finding_pairs == {
        ("computed_subscript", "owner"), ("direct_elements", "owner"), ("direct_elements", "buffer")
    }, finding_pairs
    assert len(result["findings"]) == 4, result["findings"]
    assert all(row["line"] != 19 for row in result["findings"]), result["findings"]
    assert len(result["loops"]) == 3, result["loops"]
    assert len(result["raw_allocations"]) == 1, result["raw_allocations"]
    returned = next(row for row in result["declarations"] if row["name"] == "make_values")
    assert returned["function_return"]
    assert next(row for row in result["declarations"] if row["name"] == "values_reference")["storage"] == "reference"
    assert next(row for row in result["declarations"] if row["name"] == "values_pointer")["storage"] == "pointer"
    assert not any(row["name"] in {"values_reference", "values_pointer", "make_values"}
                   for row in select_migration_candidates(result["declarations"], set()))
    assert result["generated_table"] is False
    assert analyze_text("src/generated/generated_tables.hpp", "std::array<int, 2> values{};")["generated_table"]
    batch_rows = [{"path": f"src/core/file{index}.cpp", "family": "std_vector", "storage": "owned",
                   "function_return": False} for index in range(11)]
    batch_rows.extend([{"path": "src/core/migrated.cpp", "family": "stx", "storage": "owned",
                        "function_return": False},
                       {"path": "src/core/generated_tables.cpp", "family": "std_array", "storage": "owned",
                        "function_return": False}])
    selected = select_migration_candidates(batch_rows, {"src/core/generated_tables.cpp"})
    batches = make_ten_edit_batches(selected)
    assert [len(batch) for batch in batches["core"]] == [10, 1], batches


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[2])
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--json", action="store_true", help="emit the full audit as JSON")
    parser.add_argument("--summary", action="store_true", help="emit only per-subsystem totals")
    parser.add_argument("--lint", action="store_true", help="fail if stx owner misuse is found")
    arguments = parser.parse_args()
    if arguments.self_test:
        self_test()
        print("sequence audit self-test passed")
        return 0
    result = audit_tree(arguments.root.resolve())
    if arguments.json:
        print(json.dumps(result, indent=2, sort_keys=True))
    elif arguments.summary:
        print(json.dumps(result["summary"], indent=2, sort_keys=True))
        print("Unreviewed candidates:", len(result["migration_candidates"]))
        print("Lint findings:", len(result["lint_findings"]))
        for finding in result["lint_findings"]:
            print(f"{finding['path']}:{finding['line']}: {finding['kind']} on {finding['name']}", file=sys.stderr)
    else:
        print("subsystem  declaration family counts  loops  raw allocations")
        for subsystem, counts in result["summary"].items():
            family_counts = ", ".join(f"{family}={count}" for family, count in counts.items()
                                       if family not in {"loop_candidates", "raw_allocations"})
            print(f"{subsystem:12} {family_counts:48} {counts.get('loop_candidates', 0):5} "
                  f"{counts.get('raw_allocations', 0):15}")
        print("\n10-edit batches (internal storage declarations):")
        for subsystem, batches in result["ten_edit_batches"].items():
            for batch_number, batch in enumerate(batches, 1):
                print(f"{subsystem} batch {batch_number}: " + ", ".join(
                    f"{item['path']}:{item['line']} {item['family']} {item['name']}" for item in batch))
        for finding in result["lint_findings"]:
            print(f"{finding['path']}:{finding['line']}: {finding['kind']} on stx owner {finding['name']}",
                  file=sys.stderr)
        if result["raw_allocations"]:
            print("\nRaw allocation review sites:")
            for allocation in result["raw_allocations"]:
                print(f"{allocation['path']}:{allocation['line']}: {allocation['kind']}: {allocation['text']}")
    if arguments.lint and result["lint_findings"]:
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
