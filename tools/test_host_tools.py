"""Static checks of the build-time tool mechanism (cmake/HostTools.cmake).

A cross build cannot run what it compiles, so every add_custom_command and
add_custom_target that runs a program this project builds must name it
through gui_forms_host_tool_for (a variable), never by its target name or
$<TARGET_FILE:...> directly; and every tool so resolved must be one
cmake/HostTools.cmake lists. These checks read the CMake sources only.
"""
from __future__ import annotations

import re
import unittest
from pathlib import Path

ROOT: Path = Path(__file__).resolve().parents[1]
# The project's own CMake: the top-level list and its modules. tools/*/ and
# examples/ hold separate projects, which a cross build does not configure.
SOURCES: tuple[Path, ...] = (ROOT / 'CMakeLists.txt', *sorted((ROOT / 'cmake').glob('*.cmake')))
KEYWORDS: frozenset[str] = frozenset({
    'COMMAND', 'DEPENDS', 'OUTPUT', 'BYPRODUCTS', 'COMMENT', 'WORKING_DIRECTORY', 'VERBATIM', 'USES_TERMINAL',
    'DEPFILE', 'MAIN_DEPENDENCY', 'IMPLICIT_DEPENDS', 'JOB_POOL', 'JOB_SERVER_AWARE', 'COMMAND_EXPAND_LISTS',
    'APPEND', 'CODEGEN', 'SOURCES', 'ALL', 'POST_BUILD', 'PRE_BUILD', 'PRE_LINK', 'TARGET'})


def strip_comments(text: str) -> str:
    """The text without CMake line comments (a # outside a quoted string)."""
    lines: list[str] = []
    line: str
    for line in text.splitlines():
        quoted: bool = False
        index: int
        character: str
        cut: int = len(line)
        for index, character in enumerate(line):
            if character == '"' and (index == 0 or line[index - 1] != '\\'):
                quoted = not quoted
            elif character == '#' and not quoted:
                cut = index
                break
        lines.append(line[:cut])
    return '\n'.join(lines)


def calls(text: str, name: str) -> list[str]:
    """The argument text of every call of `name` in text."""
    found: list[str] = []
    match: re.Match[str]
    for match in re.finditer(r'\b' + name + r'\s*\(', text):
        depth: int = 1
        index: int = match.end()
        while index < len(text) and depth:
            if text[index] == '(':
                depth += 1
            elif text[index] == ')':
                depth -= 1
            index += 1
        found.append(text[match.end():index - 1])
    return found


def executable_targets(texts: list[str]) -> set[str]:
    """The executables the project's CMake defines (built or aliased), not imported ones."""
    targets: set[str] = set()
    text: str
    for text in texts:
        arguments: str
        for arguments in calls(text, 'add_executable'):
            words: list[str] = arguments.split()
            if words and 'IMPORTED' not in words[1:2] and not words[0].startswith('$'):
                targets.add(words[0].strip('"'))
    return targets


def commands(arguments: str) -> list[str]:
    """The program word of each COMMAND in a custom command's arguments."""
    words: list[str] = arguments.split()
    programs: list[str] = []
    index: int
    word: str
    for index, word in enumerate(words):
        if word == 'COMMAND' and index + 1 < len(words) and words[index + 1] not in KEYWORDS:
            programs.append(words[index + 1].strip('"'))
    return programs


class HostToolTests(unittest.TestCase):
    def setUp(self) -> None:
        self.texts: list[str] = [strip_comments(path.read_text(encoding='utf-8')) for path in SOURCES]
        self.targets: set[str] = executable_targets(self.texts)

    def test_no_custom_command_runs_a_project_executable_directly(self) -> None:
        offenders: list[str] = []
        path: Path
        text: str
        for path, text in zip(SOURCES, self.texts):
            for name in ('add_custom_command', 'add_custom_target'):
                arguments: str
                for arguments in calls(text, name):
                    program: str
                    for program in commands(arguments):
                        named: re.Match[str] | None = re.fullmatch(r'\$<TARGET_FILE:([^>]+)>', program)
                        target: str = named.group(1) if named else program
                        if target in self.targets:
                            offenders.append(f'{path.relative_to(ROOT)}: {name} runs {program}')
                    depended: str
                    for depended in re.findall(r'\$<TARGET_FILE:([A-Za-z0-9_:]+)>', arguments):
                        if depended in self.targets:
                            offenders.append(f'{path.relative_to(ROOT)}: {name} depends on $<TARGET_FILE:{depended}>')
        self.assertEqual(offenders, [], 'run these through gui_forms_host_tool_for (cmake/HostTools.cmake)')

    def test_every_resolved_tool_is_listed(self) -> None:
        host_tools: str = (ROOT / 'cmake/HostTools.cmake').read_text(encoding='utf-8')
        listed: set[str] = set()
        entry: str
        for entry in re.findall(r'^\s+"([^"|]+)\|([^"|]+)"\)?$', host_tools, re.MULTILINE):
            listed.update(entry[0].split(','))
        self.assertIn('stx_fontpack::tool', listed)
        resolved: set[str] = set()
        text: str
        for text in self.texts:
            arguments: str
            for arguments in calls(text, 'gui_forms_host_tool_for'):
                words: list[str] = arguments.split()
                if len(words) >= 2 and not words[1].startswith('"$'):
                    resolved.add(words[1].strip('"'))
        resolved.discard('${tool}')
        self.assertTrue(resolved, 'no call of gui_forms_host_tool_for found')
        self.assertEqual(sorted(resolved - listed), [])

    def test_form_compiler_default_resolves_through_the_host(self) -> None:
        forms: str = (ROOT / 'cmake/GUIFormsForms.cmake').read_text(encoding='utf-8')
        self.assertEqual(forms.count('gui_forms_host_form_compiler(compiler)'), 3)
        self.assertIn('GUIForms::form_compiler,gui_forms_form_compiler|gui_forms_form_compiler',
                      (ROOT / 'cmake/HostTools.cmake').read_text(encoding='utf-8'))

    def test_the_sdk_installs_and_loads_the_mechanism(self) -> None:
        top: str = (ROOT / 'CMakeLists.txt').read_text(encoding='utf-8')
        self.assertIn('install(FILES cmake/HostTools.cmake DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/GUIForms '
                      'RENAME GUIFormsHostTools.cmake)', top)
        config: str = (ROOT / 'cmake/GUIFormsConfig.cmake.in').read_text(encoding='utf-8')
        loads: int = config.index('include("${CMAKE_CURRENT_LIST_DIR}/GUIFormsHostTools.cmake")')
        self.assertLess(loads, config.index('include("${CMAKE_CURRENT_LIST_DIR}/GUIFormsForms.cmake")'))

    def test_consumers_register_their_own_tools(self) -> None:
        host_tools: str = (ROOT / 'cmake/HostTools.cmake').read_text(encoding='utf-8')
        self.assertIn('function(gui_forms_add_host_tool file)', host_tools)
        self.assertIn('foreach(_gf_given IN LISTS GUI_FORMS_HOST_TOOLS_DIR)', host_tools)

    def test_the_old_per_tool_settings_are_gone(self) -> None:
        text: str
        for text in self.texts:
            self.assertNotIn('GUI_FORMS_STOCK_ICON_GENERATOR', text)
            self.assertNotIn('GUI_FORMS_FONTPACK_TOOL', text)


if __name__ == '__main__':
    unittest.main()
