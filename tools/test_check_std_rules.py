"""Tests that check_std_rules' whole-text reading gives what the line-by-line reading gave.

strip_comments_and_literals became one regular-expression pass, and a rule's
pattern is searched once over the joined lines instead of once per line. Both
must give exactly what the earlier code gave: REFERENCE_STRIP below is the
character loop it replaced, and per_line() the search of each line.
"""
from __future__ import annotations
import importlib.util
from pathlib import Path
import random
import re
import sys
import unittest

TOOL: Path = Path(__file__).resolve().parent / "check_std_rules.py"


def load_tool():
    specification = importlib.util.spec_from_file_location("check_std_rules_under_test", TOOL)
    module = importlib.util.module_from_spec(specification)
    sys.modules["check_std_rules_under_test"] = module
    specification.loader.exec_module(module)
    return module


rules = load_tool()


def reference_strip(text: str) -> str:
    """The character loop strip_comments_and_literals replaced, unchanged."""
    result: list[str] = []
    index: int = 0
    length: int = len(text)
    while index < length:
        character: str = text[index]
        following: str = text[index + 1] if index + 1 < length else ''
        if character == '/' and following == '/':
            while index < length and text[index] != '\n':
                index += 1
            continue
        if character == '/' and following == '*':
            index += 2
            while index < length and not (text[index] == '*' and index + 1 < length and text[index + 1] == '/'):
                if text[index] == '\n':
                    result.append('\n')
                index += 1
            index += 2
            continue
        raw: re.Match[str] | None = None
        if character == 'R' and following == '"' and (index == 0 or not (text[index - 1].isalnum() or
                                                                         text[index - 1] == '_')):
            raw = re.compile(r'R"([^()\\ \n]{0,16})\(').match(text, index)
        if raw is not None:
            closing: str = ')' + raw.group(1) + '"'
            end: int = text.find(closing, raw.end())
            end = length if end < 0 else end + len(closing)
            result.append(' ')
            result.append('\n' * text.count('\n', index, end))
            index = end
            continue
        if character in ('"', "'"):
            if character == "'" and index > 0 and text[index - 1].isalnum() and following.isalnum():
                result.append(' ')
                index += 1
                continue
            quote: str = character
            result.append(' ')
            index += 1
            while index < length and text[index] != quote:
                if text[index] == '\\':
                    index += 1
                elif text[index] == '\n':
                    break
                index += 1
            index += 1
            continue
        result.append(character)
        index += 1
    return ''.join(result)


def per_line(pattern: str, lines: list[str]) -> list[int]:
    compiled: re.Pattern[str] = re.compile(pattern)
    numbers: list[int] = []
    number: int
    line: str
    for number, line in enumerate(lines, start=1):
        if compiled.search(line):
            numbers.append(number)
    return numbers


STRIP_FIXTURES: tuple[str, ...] = (
    'int a = 1\'000; // std::rand()\nchar c = \'x\'; /* std::cout\n << */ auto s = "a\\"b";\n',
    'auto r = R"x(std::rand()\n)" still)x"; u8R"(not raw)"; xR"(not raw either)";\n',
    'unterminated "literal\nnext line std::rand();\n/* open block\nto the end',
    'R"(open raw\nto the end',
    '"escaped newline \\\nkeeps going" std::clock();\n',
    'trailing backslash "\\',
    "u8'a' and 1'2 and x'y' and _'z' and \u00e9'\u00e8' and 'q\n",
    '/*/ not closed by its own star */ code; /**/ more; ///\n',
)
ALPHABET: str = '/*"\'\\R()\n a1_xé\t;:'


class StripTests(unittest.TestCase):
    def test_fixtures_strip_as_the_character_loop(self) -> None:
        fixture: str
        for fixture in STRIP_FIXTURES:
            self.assertEqual(rules.strip_comments_and_literals(fixture), reference_strip(fixture), repr(fixture))

    def test_random_text_strips_as_the_character_loop(self) -> None:
        generator: random.Random = random.Random(20261116)
        trial: int
        for trial in range(4000):
            text: str = ''.join(generator.choice(ALPHABET) for _ in range(generator.randrange(0, 40)))
            self.assertEqual(rules.strip_comments_and_literals(text), reference_strip(text), repr(text))


MATCH_LINES: tuple[str, ...] = (
    '#include <regex>', '  #  include "cstdio"', 'int x = std::rand();', 'int y = std :: rand ();',
    'engine.rand(); widget->system(1); operand(2);', 'std::', ':: rand();', 'rand', '();',
    'std::cout << 1;', 'wchar_t w;', '', '   ', 'auto t = std::clock();', 'clock ()',
    'assert(x); static_assert(y);', 'pthread_create(&t, 0, f, 0);', 'std::\tformat("{}", 1);',
)


class WholeTextTests(unittest.TestCase):
    def test_every_rule_finds_the_lines_a_line_search_finds(self) -> None:
        texts: list[list[str]] = [list(MATCH_LINES), ('x\r\nstd::rand()\r\n\x0cstd::\x0b rand()\n').splitlines(),
                                  'std\n::rand()\nrand\n(\n'.splitlines(), []]
        rule: object
        for rule in rules.RULES:
            pattern: str
            for pattern in rule.names + rule.headers:
                compiled = rules.line_pattern(pattern)
                self.assertIsNotNone(compiled.whole, pattern)
                lines: list[str]
                for lines in texts:
                    joined = rules.joined_lines(lines)
                    self.assertEqual(rules.matching_lines(compiled, lines, joined), per_line(pattern, lines),
                                     pattern + ' over ' + repr(lines))

    def test_patterns_the_rewriting_does_not_cover_stay_per_line(self) -> None:
        unsafe: str
        for unsafe in (r'\Afoo', r'foo\Z', r'\Bx', r'(a)\1', r'\x41', r'(?s)a.b', r'(?x) a', r'[\s,]x',
                       r'(?P<n>a)', 'a\nb', r'[abc'):
            self.assertIsNone(rules.line_safe(unsafe), unsafe)
        self.assertEqual(rules.line_safe(r'[^;]\s\W\D'), r'[^;\n][^\S\n][^\w\n][^\d\n]')
        self.assertEqual(rules.line_safe(r'[]a]x'), r'[]a]x')
        self.assertEqual(rules.line_safe(r'(?i)std'), r'(?i)std')
        lines: list[str] = ['a;b', 'ab', '']
        compiled = rules.line_pattern(r'\Aa;')
        self.assertIsNone(compiled.whole)
        self.assertEqual(rules.matching_lines(compiled, lines, rules.joined_lines(lines)), [1])
        negated = rules.line_pattern(r'b[^;]*$')
        self.assertEqual(rules.matching_lines(negated, lines, rules.joined_lines(lines)), per_line(r'b[^;]*$', lines))


CONFIG: Path = Path(__file__).resolve().parent / "std_rules.toml"


def config_rule(identifier: str) -> object:
    """One of GUI.Forms' own rules in std_rules.toml, compiled."""
    settings = rules.read_config(CONFIG)
    chosen: list = [rule for rule in settings.custom_rules if rule.identifier == identifier]
    compiled: list = rules.compile_rules(chosen)
    return compiled[0]


def config_hits(identifier: str, text: str) -> list[int]:
    """The lines of `text` the rule finds, after comments and literals are stripped."""
    compiled = config_rule(identifier)
    stripped: list[str] = rules.strip_comments_and_literals(text).splitlines()
    joined = rules.joined_lines(stripped)
    hits: list[int] = []
    pattern: object
    for pattern in compiled.names:
        hits.extend(rules.matching_lines(pattern, stripped, joined))
    return sorted(set(hits))


class StxcGateRuleTests(unittest.TestCase):
    """The STXC D1 gates std_rules.toml carries (CERT FLP30-C, ERR50-CPP)."""

    def test_float_loop_counters_are_found(self) -> None:
        text: str = ("for (double y = 1.0; y < 4.0; y += 1.0) {}\n"
                     "for (float x{0.0F}; x < 1.0F; x += 0.5F) {}\n"
                     "for (const long double t = 0.0L; t < 1.0L;) {}\n")
        self.assertEqual(config_hits("float-loop-counter", text), [1, 2, 3])

    def test_integer_counters_and_range_loops_pass(self) -> None:
        text: str = ("for (int row = 0; row < 4; ++row) {}\n"
                     "for (const double value : values) {}\n"
                     "for (float sample : stereo) {}\n"
                     "// for (double y = 0.0; y < 1.0; y += 1.0)\n"
                     "const char* text = \"for (double y = 0.0;\";\n")
        self.assertEqual(config_hits("float-loop-counter", text), [])

    def test_bare_termination_is_found(self) -> None:
        text: str = ("std::abort();\n"
                     "if (broken) std::terminate();\n"
                     "::abort();\n"
                     "std::_Exit(1);\n"
                     "_Exit(2);\n"
                     "std::quick_exit(3);\n")
        self.assertEqual(config_hits("bare-termination", text), [1, 2, 3, 4, 5, 6])

    def test_members_named_abort_or_terminate_pass(self) -> None:
        text: str = ("abort();\n"
                     "frame.abort();\n"
                     "(*frame).abort();\n"
                     "void PreparedSkiaFrame::abort() noexcept {}\n"
                     "gf_status terminate(gf_object surface) const noexcept;\n"
                     "detail::fail_fast(\"site\", \"message\");\n")
        self.assertEqual(config_hits("bare-termination", text), [])


def built_in_hits(identifier: str, text: str) -> list[int]:
    """The lines of `text` a built-in rule finds, after comments and literals are stripped."""
    compiled = rules.compile_rules([rules.RULES_BY_IDENTIFIER[identifier]])[0]
    lines: list[str] = text.splitlines()
    stripped: list[str] = rules.strip_comments_and_literals(text).splitlines()
    hits: list[int] = []
    pattern: object
    for pattern in compiled.headers:
        hits.extend(rules.matching_lines(pattern, lines, rules.joined_lines(lines)))
    for pattern in compiled.names:
        hits.extend(rules.matching_lines(pattern, stripped, rules.joined_lines(stripped)))
    return sorted(set(hits))


def typed_hits(text: str) -> list[tuple[int, str]]:
    """The to_string calls in `text` that numeric-text finds, with the argument's reading."""
    return rules.typed_to_string_lines({"a.cpp": text}, {"a.cpp"}).get("a.cpp", [])


class WeakSpotRuleTests(unittest.TestCase):
    """The std:: weak-spots plan's S1 rules (2026-12-01)."""

    def test_sto_is_found(self) -> None:
        text: str = ("int a = std::stoi(text);\n"
                     "double b = stod(text);\n"
                     "value = parser.stoi(text);\n"
                     "const char* text = \"std::stod(x)\";\n")
        self.assertEqual(built_in_hits("numeric-text", text), [1, 2])

    def test_to_string_of_a_float_variable_is_found(self) -> None:
        text: str = ("void show() {\n"
                     "    float ratio = 0.5F;\n"
                     "    label = std::to_string(ratio);\n"
                     "}\n")
        self.assertEqual(typed_hits(text), [(3, "floating")])

    def test_to_string_of_an_int_variable_is_allowed(self) -> None:
        text: str = ("void show(int count) {\n"
                     "    long total = count * 2;\n"
                     "    label = std::to_string(count) + std::to_string(total) + std::to_string(7);\n"
                     "    label = std::to_string(static_cast<std::uint32_t>(ratio * 2.0));\n"
                     "    // std::to_string(1.5)\n"
                     "}\n")
        self.assertEqual(typed_hits(text), [])

    def test_to_string_of_an_unknown_type_is_found(self) -> None:
        text: str = ("void show() {\n"
                     "    label = std::to_string(mystery());\n"
                     "}\n")
        self.assertEqual(typed_hits(text), [(2, "unknown")])

    def test_to_string_reads_members_auto_and_literals(self) -> None:
        text: str = ("struct Box { double width; int count; };\n"
                     "void show(const Box& box) {\n"
                     "    auto wide = box.width;\n"
                     "    label = std::to_string(wide);\n"
                     "    label = std::to_string(box.count);\n"
                     "    label = std::to_wstring(3.5);\n"
                     "}\n")
        self.assertEqual(typed_hits(text), [(4, "floating"), (6, "floating")])

    def test_a_project_to_string_is_not_std(self) -> None:
        text: str = ("enum class Mode { wide, narrow };\n"
                     "std::string to_string(Mode mode);\n"
                     "void show(Mode mode, double ratio) {\n"
                     "    label = to_string(mode);\n"
                     "    label = std::to_string(ratio);\n"
                     "}\n")
        self.assertEqual(typed_hits(text), [(5, "floating")])

    def test_random_engines_are_found(self) -> None:
        text: str = ("#include <random>\n"
                     "std::mt19937 engine(seed);\n"
                     "std::uniform_int_distribution<int> pick(0, 5);\n"
                     "std::random_device device;\n"
                     "std::shuffle(begin, end, engine);\n"
                     "stxlib::Random random;\n")
        self.assertEqual(built_in_hits("random-engines", text), [1, 2, 3, 4])

    def test_rule_paths_scope_a_rule(self) -> None:
        import subprocess
        import tempfile
        with tempfile.TemporaryDirectory() as scratch:
            root: Path = Path(scratch)
            (root / "src").mkdir()
            (root / "lab").mkdir()
            (root / "src" / "a.cpp").write_text("int a = std::stoi(t);\n", encoding="utf-8")
            (root / "lab" / "b.cpp").write_text("int b = std::stoi(t);\n", encoding="utf-8")
            (root / "rules.toml").write_text('paths = ["src", "lab"]\n[rule_paths]\n"numeric-text" = ["src/*"]\n',
                                             encoding="utf-8")
            done = subprocess.run([sys.executable, "-I", str(TOOL), "--config", str(root / "rules.toml")],
                                  capture_output=True, text=True)
            self.assertEqual(done.returncode, 1)
            self.assertIn("src/a.cpp:1: [numeric-text]", done.stdout)
            self.assertNotIn("lab/b.cpp", done.stdout)
            (root / "rules.toml").write_text('paths = ["src"]\n[rule_paths]\n"no-such-rule" = ["src/*"]\n',
                                             encoding="utf-8")
            refused = subprocess.run([sys.executable, "-I", str(TOOL), "--config", str(root / "rules.toml")],
                                     capture_output=True, text=True)
            self.assertEqual(refused.returncode, 2)
            self.assertIn("rule_paths: no rule in force named no-such-rule", refused.stderr)

    def test_a_suppression_of_a_disabled_rule_is_not_malformed(self) -> None:
        import subprocess
        import tempfile
        with tempfile.TemporaryDirectory() as scratch:
            root: Path = Path(scratch)
            (root / "src").mkdir()
            (root / "src" / "main.cpp").write_text(
                "// std-rules: allow(locale-change) the program chooses its locale\nstd::setlocale(LC_ALL, \"\");\n",
                encoding="utf-8")
            (root / "rules.toml").write_text('paths = ["src"]\ndisable = ["locale-change"]\n', encoding="utf-8")
            done = subprocess.run([sys.executable, "-I", str(TOOL), "--config", str(root / "rules.toml")],
                                  capture_output=True, text=True)
            self.assertEqual(done.returncode, 0, done.stdout + done.stderr)

    def test_iostreams_rule_finds_streams(self) -> None:
        text: str = ("#include <iostream>\n"
                     "std::cout << value;\n"
                     "std::ostringstream stream;\n"
                     "stream << std::setprecision(3);\n"
                     "console.write(text);\n")
        self.assertEqual(config_hits("iostreams", text), [2, 3, 4])


class NoLongRuleTests(unittest.TestCase):
    """No code depends on long (owner, 2026-12-14): the platform-long and
    long-conversions rules in std_rules.toml, and where long stays allowed."""

    def test_long_types_and_l_literals_are_found(self) -> None:
        text: str = ("long count = 0;\n"
                     "unsigned long mask{};\n"
                     "const long long total = 0;\n"
                     "long double precise = 0.0;\n"
                     "const auto cast = static_cast<long>(value);\n"
                     "const auto one = 1UL;\n"
                     "const auto low = std::max(0L, value);\n"
                     "const auto wide = 1.5L;\n"
                     "const auto hex = 0xFFlu;\n")
        self.assertEqual(config_hits("platform-long", text), [1, 2, 3, 4, 5, 6, 7, 8, 9])

    def test_fixed_width_code_and_prose_pass(self) -> None:
        text: str = ("// a long comment naming long and 0L\n"
                     "const char* note = \"a long string, 1UL\";\n"
                     "const std::int64_t total = 1;\n"
                     "const std::uint64_t bits = 1ULL << 40U;\n"
                     "const std::int64_t big = 0xFFll;\n"
                     "int along = 0, longest = 0, belong2L = 0;\n"
                     "const float half = 0.5F;\n")
        self.assertEqual(config_hits("platform-long", text), [])

    def test_long_returning_conversions_are_found(self) -> None:
        text: str = ("const auto a = std::lround(x);\n"
                     "const auto b = llround(x);\n"
                     "const auto c = std::lrint(x);\n"
                     "const auto d = std::llroundf(x);\n"
                     "const auto e = strtol(text, nullptr, 10);\n"
                     "const auto f = std::strtoull(text, nullptr, 16);\n"
                     "const auto g = atol(text);\n"
                     "const auto h = std::labs(v);\n")
        self.assertEqual(config_hits("long-conversions", text), [1, 2, 3, 4, 5, 6, 7, 8])

    def test_int64_rounding_and_lookalikes_pass(self) -> None:
        text: str = ("const std::int64_t a = gui_forms::detail::round_to_int64(x);\n"
                     "const double b = std::round(x);\n"
                     "const auto c = rounding.lround(x);\n"
                     "const auto d = my_lround(x);\n"
                     "const auto e = (*maths).strtol(text);\n"
                     "// std::lround(x) in prose\n")
        self.assertEqual(config_hits("long-conversions", text), [])

    def test_long_is_allowed_only_at_the_os_boundaries(self) -> None:
        import subprocess
        import tempfile
        with tempfile.TemporaryDirectory() as scratch:
            root: Path = Path(scratch)
            files: dict[str, str] = {
                "src/core/portable.cpp": "long count = 0;\n",
                "include/gui_forms/public.hpp": "unsigned long size() noexcept;\n",
                "src/surface/linux/x11.cpp": "const long data = message.data.l[0];\n",
                "src/surface/windows/w.cpp": "const int x = static_cast<int>(std::lround(v));\n",
                "src/host/linux/frame_sync/x11_frame_sync.cpp": "unsigned value(long low, long high) noexcept;\n",
            }
            for relative, text in files.items():
                (root / relative).parent.mkdir(parents=True, exist_ok=True)
                (root / relative).write_text(text, encoding="utf-8")
            done = subprocess.run([sys.executable, "-I", str(TOOL), "--config", str(CONFIG), "--root", str(root),
                                   str(root / "src"), str(root / "include")], capture_output=True, text=True)
            self.assertEqual(done.returncode, 1, done.stdout + done.stderr)
            self.assertIn("src/core/portable.cpp:1: [platform-long]", done.stdout)
            self.assertIn("include/gui_forms/public.hpp:1: [platform-long]", done.stdout)
            self.assertIn("src/surface/windows/w.cpp:1: [long-conversions]", done.stdout)
            self.assertNotIn("src/surface/linux/x11.cpp", done.stdout)
            self.assertNotIn("x11_frame_sync.cpp", done.stdout)
            self.assertNotIn("src/surface/windows/w.cpp:1: [platform-long]", done.stdout)


if __name__ == "__main__":
    unittest.main()
