#!/usr/bin/env python3
"""Tests for tools/sdk_components.py: an installed SDK against the components its consumers request.

The class: an SDK published without a component that a consumer's
find_package(GUIForms ... COMPONENTS ...) requires, which the consumer's
configure refuses only after publication (the devkit's Pocket Reference and
GalleryGraphics, 2026-12-29). Each test that passes an SDK has a negative
control beside it that takes one component away and must fail.
"""
from __future__ import annotations

import ast
import io
from pathlib import Path
import re
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent))
import sdk_components  # noqa: E402

ROOT: Path = Path(__file__).resolve().parents[1]
KNOWN: tuple[str, ...] = ("Core", "Controls", "Application", "Audio", "AudioLoopTransport", "GalleryModel", "Lab",
                          "DemoControls")


def make_sdk(prefix: Path, components: tuple[str, ...], known: tuple[str, ...] = KNOWN,
             tools: tuple[str, ...] = sdk_components.APP_TOOLS) -> Path:
    """An installed package at prefix as CMake writes one: a config with its component list, an
    exported targets file that defines a GUIForms:: target for each of components, and tools at
    share/GUIForms/tools."""
    package: Path = prefix / "lib" / "cmake" / "GUIForms"
    package.mkdir(parents=True)
    (package / "GUIFormsConfig.cmake").write_text(
        "include(\"${CMAKE_CURRENT_LIST_DIR}/GUIFormsTargets.cmake\")\n"
        "foreach(_gui_forms_component IN ITEMS " + " ".join(known) + ")\n"
        "    if(TARGET GUIForms::${_gui_forms_component})\n"
        "    endif()\nendforeach()\n", encoding="utf-8")
    (package / "GUIFormsTargets.cmake").write_text("".join(
        "add_library(GUIForms::" + name + " STATIC IMPORTED)\n" for name in components), encoding="utf-8")
    name: str
    for name in tools:
        write(prefix / "share" / "GUIForms" / "tools" / name, "")
    return prefix


def write(path: Path, text: str) -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")
    return path


class RequestTests(unittest.TestCase):
    def parse(self, text: str) -> list[sdk_components.Request]:
        return sdk_components.requests(Path("CMakeLists.txt"), text)

    def test_components_and_optional_components_are_told_apart(self) -> None:
        found: list[sdk_components.Request] = self.parse(
            "find_package(GUIForms 1.0 CONFIG REQUIRED\n"
            "             COMPONENTS Application Audio OPTIONAL_COMPONENTS AudioLoopTransport)\n")
        self.assertEqual(len(found), 1)
        self.assertEqual(found[0].required, ("Application", "Audio"))
        self.assertEqual(found[0].optional, ("AudioLoopTransport",))
        self.assertEqual(found[0].line, 1)

    def test_components_after_required_are_required(self) -> None:
        self.assertEqual(self.parse("find_package(GUIForms REQUIRED Controls Lab)")[0].required, ("Controls", "Lab"))

    def test_a_keyword_after_the_list_closes_it(self) -> None:
        found: sdk_components.Request = self.parse(
            "find_package(GUIForms COMPONENTS Controls CONFIG PATHS /opt/sdk NO_DEFAULT_PATH)")[0]
        self.assertEqual(found.required, ("Controls",))

    def test_comments_and_other_packages_name_nothing(self) -> None:
        found: list[sdk_components.Request] = self.parse(
            "# find_package(GUIForms COMPONENTS NotAComponent)\n"
            "find_package(GUIFormsOther COMPONENTS Elsewhere)\n"
            "find_package(Threads REQUIRED)\n"
            "find_package(GUIForms CONFIG REQUIRED COMPONENTS # the host\n"
            "    Application)\n")
        self.assertEqual([request.required for request in found], [("Application",)])
        self.assertEqual(found[0].line, 4)

    def test_the_call_is_found_in_any_case(self) -> None:
        self.assertEqual(self.parse("FIND_PACKAGE(GUIForms COMPONENTS Core)")[0].required, ("Core",))


class CheckTests(unittest.TestCase):
    def setUp(self) -> None:
        self.scratch: tempfile.TemporaryDirectory[str] = tempfile.TemporaryDirectory()
        self.root: Path = Path(self.scratch.name)

    def tearDown(self) -> None:
        self.scratch.cleanup()

    def consumer(self, text: str) -> Path:
        return write(self.root / "app" / "CMakeLists.txt", text)

    def test_an_sdk_that_installs_every_request_serves_the_consumer(self) -> None:
        sdk: Path = make_sdk(self.root / "sdk", KNOWN)
        self.consumer("find_package(GUIForms CONFIG REQUIRED COMPONENTS Application GalleryModel Lab DemoControls)\n")
        self.assertEqual(sdk_components.problems(sdk, [self.root / "app"], True), [])

    def test_negative_control_a_requested_component_missing_from_the_install_fails(self) -> None:
        sdk: Path = make_sdk(self.root / "sdk", tuple(name for name in KNOWN if name != "Lab"))
        path: Path = self.consumer("project(app)\nfind_package(GUIForms CONFIG REQUIRED COMPONENTS Application Lab)\n")
        found: list[str] = sdk_components.problems(sdk, [self.root / "app"], False)
        self.assertEqual(found, [f"{path}:2: requests GUIForms::Lab, which the SDK does not install"])

    def test_negative_control_a_component_no_sdk_defines_fails(self) -> None:
        sdk: Path = make_sdk(self.root / "sdk", KNOWN)
        self.consumer("find_package(GUIForms CONFIG REQUIRED COMPONENTS GalleryGraphics)\n")
        self.assertEqual(len(sdk_components.problems(sdk, [self.root / "app"], False)), 1)

    def test_an_optional_component_may_be_missing(self) -> None:
        sdk: Path = make_sdk(self.root / "sdk", ("Application", "Audio"), ("Application", "Audio"))
        self.consumer("find_package(GUIForms CONFIG REQUIRED COMPONENTS Application Audio "
                      "OPTIONAL_COMPONENTS AudioLoopTransport)\n")
        self.assertEqual(sdk_components.problems(sdk, [self.root / "app"], True), [])

    def test_a_component_named_by_a_variable_is_refused(self) -> None:
        sdk: Path = make_sdk(self.root / "sdk", KNOWN)
        self.consumer("find_package(GUIForms CONFIG REQUIRED COMPONENTS ${APP_COMPONENTS})\n")
        found: list[str] = sdk_components.problems(sdk, [self.root / "app"], False)
        self.assertEqual(len(found), 1)
        self.assertIn("is a variable", found[0])

    def test_build_trees_sdks_and_hidden_folders_are_not_consumers(self) -> None:
        sdk: Path = make_sdk(self.root / "sdk", ("Controls",), ("Controls",))
        self.consumer("find_package(GUIForms COMPONENTS Controls)\n")
        missing: str = "find_package(GUIForms COMPONENTS NotInstalled)\n"
        folder: str
        for folder in ("build", "build-macos", "_deps/x", ".sdk/gui-forms-sdk", ".devkit/harness"):
            write(self.root / "app" / folder / "CMakeLists.txt", missing)
        self.assertEqual(sdk_components.problems(sdk, [self.root / "app"], False), [])
        # The negative control: the same file in a source folder is read.
        write(self.root / "app" / "programs" / "more.cmake", missing)
        self.assertEqual(len(sdk_components.problems(sdk, [self.root / "app"], False)), 1)

    def test_complete_requires_every_component_the_config_knows(self) -> None:
        sdk: Path = make_sdk(self.root / "sdk", KNOWN)
        self.assertEqual(sdk_components.problems(sdk, [], True), [])

    def test_negative_control_complete_refuses_an_sdk_without_one_it_knows(self) -> None:
        sdk: Path = make_sdk(self.root / "sdk", tuple(name for name in KNOWN if name != "AudioLoopTransport"))
        self.assertEqual(sdk_components.problems(sdk, [], False), [])
        found: list[str] = sdk_components.problems(sdk, [], True)
        self.assertEqual(len(found), 1)
        self.assertIn("GUIForms::AudioLoopTransport", found[0])

    def test_a_prefix_without_a_package_fails(self) -> None:
        self.assertEqual(len(sdk_components.problems(self.root / "empty", [], False)), 1)

    def test_main_exits_with_the_verdict(self) -> None:
        sdk: Path = make_sdk(self.root / "sdk", ("Controls",), ("Controls",))
        self.consumer("find_package(GUIForms COMPONENTS Controls)\n")
        with mock.patch("sys.stdout", io.StringIO()):
            self.assertEqual(sdk_components.main(["check", "--sdk", str(sdk), "--complete", str(self.root / "app")]), 0)
        self.consumer("find_package(GUIForms COMPONENTS Controls Lab)\n")
        with mock.patch("sys.stderr", io.StringIO()) as errors:
            self.assertEqual(sdk_components.main(["check", "--sdk", str(sdk), str(self.root / "app")]), 1)
        self.assertIn("GUIForms::Lab", errors.getvalue())


class ToolTests(unittest.TestCase):
    """The class: an application runs a GUI.Forms tool from the SDK that the SDK does not install
    (Plan Paint's catalogue test and tools/message_packs.py, 2026-12-29)."""

    def setUp(self) -> None:
        self.scratch: tempfile.TemporaryDirectory[str] = tempfile.TemporaryDirectory()
        self.root: Path = Path(self.scratch.name)

    def tearDown(self) -> None:
        self.scratch.cleanup()

    def test_both_spellings_name_a_tool(self) -> None:
        self.assertEqual(sdk_components.tool_references(
            'set(check "${CMAKE_CURRENT_SOURCE_DIR}/.sdk/gui-forms-sdk/share/GUIForms/tools/message_packs.py")\n'
            'add_test(NAME t COMMAND python3 ${GUIForms_TOOLS_DIR}/check_allocator_startup.py x)\n'),
            [(1, "message_packs.py"), (2, "check_allocator_startup.py")])

    def test_a_tool_the_sdk_installs_serves_the_consumer(self) -> None:
        sdk: Path = make_sdk(self.root / "sdk", KNOWN)
        write(self.root / "app" / "CMakeLists.txt", "set(t ${GUIForms_TOOLS_DIR}/message_packs.py)\n")
        write(self.root / "app" / ".github" / "workflows" / "build.yml",
              "run: python3 .sdk/gui-forms-sdk/share/GUIForms/tools/check_allocator_startup.py app\n")
        self.assertEqual(sdk_components.problems(sdk, [self.root / "app"], True), [])

    def test_negative_control_a_tool_missing_from_the_sdk_fails_in_cmake_and_in_a_workflow(self) -> None:
        sdk: Path = make_sdk(self.root / "sdk", KNOWN, tools=("sdk_components.py",))
        cmake: Path = write(self.root / "app" / "CMakeLists.txt",
                            "set(t ${GUIForms_TOOLS_DIR}/message_packs.py)\n")
        workflow: Path = write(self.root / "app" / ".github" / "actions" / "a" / "action.yml",
                               "x: 1\nrun: python3 .sdk/gui-forms-sdk/share/GUIForms/tools/"
                               "check_allocator_startup.py\n")
        self.assertEqual(sorted(sdk_components.problems(sdk, [self.root / "app"], False)), sorted([
            f"{cmake}:1: runs share/GUIForms/tools/message_packs.py, which the SDK does not install",
            f"{workflow}:2: runs share/GUIForms/tools/check_allocator_startup.py, which the SDK does not install"]))

    def test_a_workflow_outside_github_and_its_find_package_text_are_not_read(self) -> None:
        sdk: Path = make_sdk(self.root / "sdk", ("Controls",), ("Controls",))
        write(self.root / "app" / "docs" / "example.yml", "run: share/GUIForms/tools/missing.py\n")
        write(self.root / "app" / ".github" / "workflows" / "w.yml", "# find_package(GUIForms COMPONENTS Lab)\n")
        self.assertEqual(sdk_components.problems(sdk, [self.root / "app"], False), [])

    def test_negative_control_complete_refuses_an_sdk_without_an_application_tool(self) -> None:
        sdk: Path = make_sdk(self.root / "sdk", KNOWN, tools=("sdk_components.py", "check_allocator_startup.py"))
        found: list[str] = sdk_components.problems(sdk, [], True)
        self.assertEqual(len(found), 1)
        self.assertIn("message_packs.py", found[0])


class SourceTreeTests(unittest.TestCase):
    """The checked-in package against itself: the list the check reads, and what the examples request."""

    def known(self) -> list[str]:
        text: str = (ROOT / "cmake" / "GUIFormsConfig.cmake.in").read_text(encoding="utf-8")
        match: re.Match[str] | None = sdk_components.COMPONENT_LIST.search(text)
        self.assertIsNotNone(match, "the config template's component list moved; sdk_components reads it")
        assert match is not None
        return match.group(1).split()

    def test_every_known_component_is_an_exported_target(self) -> None:
        sources: str = "\n".join(path.read_text(encoding="utf-8")
                                 for path in [ROOT / "CMakeLists.txt", *sorted((ROOT / "cmake").glob("*.cmake"))])
        exported: set[str] = set(re.findall(r"EXPORT_NAME\s+(\w+)", sources))
        name: str
        for name in self.known():
            with self.subTest(component=name):
                self.assertIn(name, exported)

    def test_the_examples_request_only_known_components(self) -> None:
        known: set[str] = set(self.known())
        path: Path
        for path in sdk_components.consumer_files(ROOT / "examples"):
            request: sdk_components.Request
            for request in sdk_components.requests(path, path.read_text(encoding="utf-8")):
                component: str
                for component in request.required + request.optional:
                    with self.subTest(path=str(path), component=component):
                        self.assertIn(component, known)

    def test_the_install_rule_installs_exactly_the_application_tools(self) -> None:
        text: str = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
        rules: list[str] = re.findall(
            r"install\(FILES([^)]*)DESTINATION \$\{CMAKE_INSTALL_DATADIR\}/GUIForms/tools\)", text)
        self.assertEqual(len(rules), 1, "one install rule puts the application tools at share/GUIForms/tools")
        self.assertEqual(sorted(Path(word).name for word in rules[0].split()), sorted(sdk_components.APP_TOOLS))

    def test_each_application_tool_runs_without_the_source_tree(self) -> None:
        # A tool that imports another tool or finds files beside itself would
        # fail when run from the SDK; the standard library only.
        allowed: set[str] = set(sys.stdlib_module_names) | {"__future__"}
        name: str
        for name in sdk_components.APP_TOOLS:
            with self.subTest(tool=name):
                source: str = (ROOT / "tools" / name).read_text(encoding="utf-8")
                tree: ast.Module = ast.parse(source)
                node: ast.AST
                for node in ast.walk(tree):
                    if isinstance(node, ast.Import):
                        self.assertTrue({alias.name.split(".")[0] for alias in node.names} <= allowed, name)
                    elif isinstance(node, ast.ImportFrom):
                        self.assertIn((node.module or "").split(".")[0], allowed, name)
                self.assertNotIn("__file__", source, name)

    def test_the_published_tree_builds_the_optional_components(self) -> None:
        # Each component an option of FEATURE_OPTIONS installs is one the config knows.
        import toolkit_configure
        options: dict[str, str] = {"GUI_FORMS_BUILD_TEXT_MASKS": "TextMasks",
                                   "GUI_FORMS_BUILD_AUDIO_LOOP_TRANSPORT": "AudioLoopTransport"}
        given: set[str] = {option.split("=")[0].removeprefix("-D") for option in toolkit_configure.FEATURE_OPTIONS}
        self.assertEqual(given, set(options))
        self.assertTrue(set(options.values()) <= set(self.known()))


if __name__ == "__main__":
    unittest.main()
