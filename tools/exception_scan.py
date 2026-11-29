#!/usr/bin/env python3
"""A lexical reader of C++ functions and exception handlers (STXC-EXC).

Shared by tools/check_exception_edges.py (gates E4 and G-EXC-2). It is not a
compiler: it blanks comments, string and character literals and
preprocessor lines (the stripping tools/check_globals.py does), follows
braces, and decides from the text before each `{` what it opens:

  function  a function body: a declarator's parameter list, then its
            qualifiers (const, noexcept, override, a trailing return type),
            or a constructor's initialiser list
  class     a class, struct or union body (its name qualifies the member
            functions defined inside it)
  handler   a `catch (...)` or `catch (<type>)` block
  block     a statement block (if, for, while, switch, try, else, do) or a
            lambda's body, which belongs to the function around it
  init      a braced initialiser, which continues the statement around it
  namespace a namespace or an extern "C" block

A function's name is the declarator's name, qualified by the classes it is
defined in (`Owner::name` when written out of line). Namespaces are not part
of the name. A destructor is noexcept unless it says noexcept(false).

Both sides of an #if are read, and functions made by macros are not seen.
"""
from __future__ import annotations

from dataclasses import dataclass, field
import re

KEYWORDS = frozenset({
    'if', 'for', 'while', 'switch', 'catch', 'return', 'sizeof', 'decltype', 'alignof', 'alignas',
    'static_assert', 'noexcept', 'requires', 'throw', 'new', 'delete', 'co_return', 'co_await', 'typeid',
    '__attribute__', '__declspec', 'defined', 'constexpr', 'else', 'do', 'try',
})

TRAILING = re.compile(r'(?:\s+|\bconst\b|\bvolatile\b|\bnoexcept\b(?:\([^()]*\))?|\boverride\b|\bfinal\b|'
                      r'\bmutable\b|&&|&|\[\[[^\]]*\]\]|\b[A-Z][A-Z0-9_]*\b(?:\([^()]*\))?)$')
RETURN_TYPE = re.compile(r'->\s*[\w:<>,\s*&]+$')
NAME_BEFORE_PAREN = re.compile(
    r'(operator\s*(?:\(\s*\)|\[\s*\]|""\s*\w+|[^\s(]+)|~?[A-Za-z_]\w*'
    r'(?:\s*<[^(){};]*>)?(?:\s*::\s*~?[A-Za-z_]\w*(?:\s*<[^(){};]*>)?)*)\s*$')
CLASS_HEAD = re.compile(r'\b(?:class|struct|union)\s+(?:\[\[[^\]]*\]\]\s*)?(?:[A-Z][A-Z0-9_]*\s+)*([A-Za-z_]\w*)')


def strip(text: str) -> str:
    """Comments, string and character literals and preprocessor lines blanked, newlines kept."""
    out: list[str] = []
    index = 0
    length = len(text)
    at_line_start = True
    while index < length:
        char = text[index]
        if at_line_start and char in ' \t':
            out.append(char)
            index += 1
            continue
        if at_line_start and char == '#':
            while index < length and text[index] != '\n':
                if text[index] == '\\' and index + 1 < length and text[index + 1] == '\n':
                    out.append(' \n')
                    index += 2
                    continue
                out.append(' ')
                index += 1
            continue
        at_line_start = False
        if text.startswith('//', index):
            while index < length and text[index] != '\n':
                out.append(' ')
                index += 1
            continue
        if text.startswith('/*', index):
            end = text.find('*/', index + 2)
            end = length if end < 0 else end + 2
            out.append(''.join('\n' if c == '\n' else ' ' for c in text[index:end]))
            index = end
            continue
        raw = re.match(r'(?:u8|u|U|L)?R"([^(\s]*)\(', text[index:index + 40])
        if raw and (index == 0 or not (text[index - 1].isalnum() or text[index - 1] == '_')):
            close = ')' + raw.group(1) + '"'
            end = text.find(close, index + raw.end())
            end = length if end < 0 else end + len(close)
            out.append(''.join('\n' if c == '\n' else ' ' for c in text[index:end]))
            index = end
            continue
        if char in '"\'':
            if char == "'" and index > 0 and text[index - 1].isalnum():
                out.append(' ')
                index += 1
                continue
            quote = char
            end = index + 1
            while end < length and text[end] != quote and text[end] != '\n':
                end += 2 if text[end] == '\\' else 1
            out.append(quote + ' ' * max(0, min(end, length) - index - 1) + (quote if end < length else ''))
            index = end + 1
            continue
        if char == '\n':
            at_line_start = True
        out.append(char)
        index += 1
    stripped = ''.join(out)
    return stripped


@dataclass
class Function:
    """A function body: its qualified name, where it is, and whether it is noexcept."""
    name: str
    line: int
    start: int
    end: int = -1
    noexcept: bool = False
    # The declaration before the body, comments and strings removed, on one
    # line (an edge may be declared by a mark in it, such as a calling
    # convention macro).
    head: str = ''


@dataclass
class Handler:
    """A catch block and the function it is in (None at namespace scope)."""
    function: Function | None
    line: int
    catch_all: bool
    caught: str
    start: int
    end: int = -1


@dataclass
class Scan:
    functions: list[Function] = field(default_factory=list)
    handlers: list[Handler] = field(default_factory=list)
    text: str = ''


def _matching_open(text: str, close: int) -> int:
    """The index of the `(` that the `)` at `close` closes, or -1."""
    depth = 0
    for index in range(close, -1, -1):
        if text[index] == ')':
            depth += 1
        elif text[index] == '(':
            depth -= 1
            if depth == 0:
                return index
    return -1


def _peel(head: str) -> tuple[str, str]:
    """The declarator part of a function head and its trailing qualifiers."""
    tail = head.rstrip()
    for _ in range(16):
        peeled = TRAILING.sub('', tail)
        peeled = RETURN_TYPE.sub('', peeled).rstrip()
        if peeled == tail:
            break
        tail = peeled
    return tail, head[len(tail):]


def _declarator_name(before: str) -> str | None:
    """The function name a declarator's parameter list follows, or None
    when the text before the `(` is not a declarator (a keyword, a lambda,
    a call inside an expression)."""
    before = before.rstrip()
    if before.endswith(']') or re.search(r'\]\s*mutable$', before):
        return None  # a lambda
    named = NAME_BEFORE_PAREN.search(before)
    if named is None:
        return None
    name = re.sub(r'\s+', '', named.group(1))
    bare = re.sub(r'<.*', '', name.split('::')[-1])
    if bare in KEYWORDS or bare.isupper():
        return None
    prefix = before[:named.start()].rstrip()
    if prefix.endswith(('=', ',', '(', '?', '.', '->', '!', '&&', '||', '<<', '+', '-', '/')) \
            or re.search(r'(?<!:):$', prefix) or re.search(r'\b(?:return|throw|co_return)$', prefix):
        return None  # an expression (a call or a temporary), not a declarator
    return name


def classify(head: str) -> tuple[str, str, bool]:
    """What a `{` opens, from the statement text before it: (kind, name, noexcept)."""
    flat = ' '.join(head[-2000:].split())
    flat = re.sub(r'^(?:(?:public|private|protected)\s*:\s*)+', '', flat)
    if not flat:
        return 'block', '', False
    if re.search(r'\bnamespace\b[^;()]*$', flat) or re.search(r'\bextern\s*"\s*"$', flat):
        return 'namespace', '', False
    caught = re.search(r'\bcatch\s*\((.*)\)$', flat)
    if caught and _matching_open(flat, len(flat) - 1) == caught.start(1) - 1:
        return 'handler', caught.group(1).strip(), False
    if re.search(r'(?:^|[\s;}])(?:else|do|try)$', flat) and not re.search(r'\)\s*(?:\w+\s*)*try$', flat):
        return 'block', '', False
    function_try = re.search(r'\btry$', flat)
    if function_try:
        flat = flat[:function_try.start()].rstrip()
    # A constructor with an initialiser list: the first `) :` whose `(`
    # follows a declarator's name.
    for colon in re.finditer(r'\)\s*(?:noexcept(?:\([^()]*\))?\s*)?:(?!:)', flat):
        opening = _matching_open(flat, colon.start())
        if opening < 0:
            continue
        name = _declarator_name(flat[:opening])
        if name is None:
            continue
        qualifiers = flat[colon.start() + 1:colon.end()]
        noexcept = bool(re.search(r'\bnoexcept\b(?!\s*\(\s*false\s*\))', qualifiers))
        return 'function', name, noexcept
    declarator, qualifiers = _peel(flat)
    if not declarator.endswith(')'):
        if CLASS_HEAD.search(flat) and '=' not in flat and '(' not in flat:
            return 'class', CLASS_HEAD.search(flat).group(1), False
        if re.search(r'\]\s*(?:mutable\s*)?$', flat):
            return 'block', '', False  # a lambda without parameters
        return 'init', '', False
    opening = _matching_open(declarator, len(declarator) - 1)
    if opening < 0:
        return 'block', '', False  # a for statement's last clause, cut at its `;`
    before = declarator[:opening].rstrip()
    name = _declarator_name(before)
    if name is None:
        named = NAME_BEFORE_PAREN.search(before)
        bare = re.sub(r'<.*', '', re.sub(r'\s+', '', named.group(1)).split('::')[-1]) if named else ''
        return ('block' if bare in KEYWORDS or before.endswith(']') or not named else 'init'), '', False
    noexcept = bool(re.search(r'\bnoexcept\b(?!\s*\(\s*false\s*\))', qualifiers))
    bare = re.sub(r'<.*', '', name.split('::')[-1])
    if bare.startswith('~') and not re.search(r'\bnoexcept\s*\(\s*false\s*\)', qualifiers):
        noexcept = True
    return 'function', name, noexcept


def scan(text: str) -> Scan:
    """Every function body and catch block in `text`."""
    masked = strip(text)
    result = Scan(text=masked)
    newline_offsets = [index for index, char in enumerate(masked) if char == '\n']

    def line_of(offset: int) -> int:
        low, high = 0, len(newline_offsets)
        while low < high:
            middle = (low + high) // 2
            if newline_offsets[middle] < offset:
                low = middle + 1
            else:
                high = middle
        return low + 1

    # Each open scope: (kind, saved statement start, class name, Function, Handler).
    stack: list[tuple[str, int, str, Function | None, Handler | None]] = []
    head_start = 0
    for index, char in enumerate(masked):
        if char == ';':
            head_start = index + 1
        elif char == '{':
            kind, name, noexcept = classify(masked[head_start:index])
            function: Function | None = None
            handler: Handler | None = None
            if kind == 'function':
                owners = [scope[2] for scope in stack if scope[0] == 'class']
                qualified = name if '::' in name or not owners else '::'.join(owners) + '::' + name
                head = ' '.join(masked[head_start:index][-2000:].split())
                function = Function(qualified, line_of(index), index, noexcept=noexcept, head=head)
                result.functions.append(function)
            elif kind == 'handler':
                enclosing = next((scope[3] for scope in reversed(stack) if scope[3] is not None), None)
                handler = Handler(enclosing, line_of(index), name == '...', name, index)
                result.handlers.append(handler)
            stack.append((kind, head_start, name if kind == 'class' else '', function, handler))
            head_start = index + 1
        elif char == '}':
            if not stack:
                head_start = index + 1
                continue
            kind, saved, _, function, handler = stack.pop()
            if function is not None:
                function.end = index
            if handler is not None:
                handler.end = index
            head_start = saved if kind == 'init' else index + 1
    return result
