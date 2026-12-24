"""build_sdk.py configures exactly as ci_build.py's build_toolkit does, less tests and programs."""
from __future__ import annotations

import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import build_sdk
import ci_build

# Options whose values are paths of the tree or build that ran the configure;
# only their presence and file names are compared.
PATH_OPTIONS: dict[str, str] = {"CMAKE_TOOLCHAIN_FILE": "cmake/llvm.cmake"}
# Options the two set differently by design: CI also describes the tree for
# the test cache (gui_forms_tests builds the tests against it); each
# installs into its own prefix.
# CI's tree packs the test cache and pins the reference arithmetic (the
# tests' bytes); an SDK is a deployment build with contraction on
# (tools/toolkit_configure.py, toolkit_options).
DIFFERENT_BY_DESIGN: dict[str, tuple[str, str]] = {"GUI_FORMS_TEST_CACHE": ("ON", "OFF"),
                                                   "GUI_FORMS_REFERENCE_ARITHMETIC": ("ON", "OFF")}


class Captured(Exception):
    """Stops build_toolkit at its configure, carrying the command."""

    def __init__(self, command: list[str]) -> None:
        super().__init__("captured")
        self.command: list[str] = command


def capture_configure(toolkit: Path, configure: list[str]) -> None:
    raise Captured(configure)


def ignore_preparation(source: Path, fetch_text: bool) -> None:
    return None


def definitions(command: list[str]) -> dict[str, str]:
    """The -D options of a cmake configure command, by name."""
    result: dict[str, str] = {}
    argument: str
    for argument in command:
        if argument.startswith("-D"):
            parts: tuple[str, str, str] = argument[2:].partition("=")
            result[parts[0]] = parts[2]
    return result


# The option CI's tree adds: the text masks, for the SDK-consumer link test
# (tools/ci_build.py). The Gallery model, the lab and the demonstration
# controls are in every SDK (toolkit_configure.toolkit_options).
CI_EXAMPLE_OPTIONS: tuple[str, ...] = ("GUI_FORMS_BUILD_TEXT_MASKS",)


def ci_configure(host: str, build: Path) -> list[str]:
    """The configure command ci_build.build_toolkit runs for host, without running anything.

    Run as outside GitHub Actions: there, ci_build also requires the effect
    verifier on Linux (GUI_FORMS_EFFECT_VERIFY_REQUIRED), a gate on the CI
    image that changes nothing built, so the SDK does not set it."""
    outside_actions: dict[str, str] = dict(os.environ)
    outside_actions.pop("GITHUB_ACTIONS", None)
    with mock.patch.object(ci_build, "prepare_host", ignore_preparation), \
            mock.patch.object(ci_build, "configure_tree", capture_configure), \
            mock.patch.dict(os.environ, outside_actions, clear=True):
        try:
            ci_build.build_toolkit(host, build, build / "gui-forms-sdk", 1)
        except Captured as captured:
            return captured.command
    raise AssertionError("build_toolkit did not configure")


class ConfigureOptionTests(unittest.TestCase):
    def test_each_host_configures_as_ci_does(self) -> None:
        target: str
        for target in ("windows-x64", "windows-arm64", "macos-arm64", "linux-x64", "linux-arm64"):
            with self.subTest(target=target), tempfile.TemporaryDirectory() as directory:
                build: Path = Path(directory)
                ci: dict[str, str] = definitions(ci_configure(build_sdk.TARGET_HOSTS[target], build))
                sdk: dict[str, str] = definitions(build_sdk.configure_command(
                    target, build_sdk.ROOT, build / "sdk-tree", build / "prefix"))
                # CI's SDK also builds the text masks; the default SDK
                # leaves them to --features all.
                name: str
                for name in CI_EXAMPLE_OPTIONS:
                    self.assertEqual(ci.pop(name, None), "ON")
                # CI's tree builds the C++20 module on macOS and Linux, for
                # the tests' module consumer (STXC audit J5); an SDK leaves
                # it to GUI_FORMS_BUILD_MODULE.
                expected_module: str | None = None if target.startswith("windows") else "ON"
                self.assertEqual(ci.pop("GUI_FORMS_BUILD_MODULE", None), expected_module)
                # Neither the CI tree nor an SDK links bitcode (owner,
                # 2026-11-29: consumers link plain machine code); both get
                # GUI_FORMS_LTO=OFF from toolkit_configure.toolkit_options.
                self.assertEqual(ci.get("GUI_FORMS_LTO"), "OFF")
                self.assertEqual(sdk.get("GUI_FORMS_LTO"), "OFF")
                # CI's own choice (tools/ci_build.py, 2026-11-17): warnings
                # as failures; an SDK leaves -Werror to its consumer.
                self.assertEqual(ci.pop("GUI_FORMS_WARNINGS_AS_ERRORS", None), "ON")
                self.assertEqual(sorted(ci), sorted(sdk))
                name: str
                for name in ci:
                    if name == "CMAKE_INSTALL_PREFIX":
                        continue
                    if name in PATH_OPTIONS:
                        self.assertTrue(Path(ci[name]).as_posix().endswith(PATH_OPTIONS[name]), ci[name])
                        self.assertTrue(Path(sdk[name]).as_posix().endswith(PATH_OPTIONS[name]), sdk[name])
                    elif name in DIFFERENT_BY_DESIGN:
                        self.assertEqual((ci[name], sdk[name]), DIFFERENT_BY_DESIGN[name])
                    else:
                        self.assertEqual(sdk[name], ci[name], name)
                # Every SDK installs the Gallery model and what it links
                # (cp14 decision 1): gui_forms_devkit builds the programs from it.
                for name in ("GUI_FORMS_BUILD_GALLERY_MODEL", "GUI_FORMS_INSTALL_GALLERY_MODEL",
                             "GUI_FORMS_INSTALL_LAB"):
                    self.assertEqual(sdk[name], "ON", name)
                self.assertNotIn("GUI_FORMS_BUILD_GALLERY", sdk)
                self.assertEqual(sdk["CMAKE_INSTALL_PREFIX"], str(build / "prefix"))

    def test_all_features_add_only_the_optional_components(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            build: Path = Path(directory)
            default: list[str] = build_sdk.configure_command(
                "windows-x64", build_sdk.ROOT, build / "tree", build / "prefix")
            every: list[str] = build_sdk.configure_command(
                "windows-x64", build_sdk.ROOT, build / "tree", build / "prefix", "all")
        self.assertEqual(every[:len(default)], default)
        self.assertEqual(definitions(every[len(default):]), {
            "GUI_FORMS_BUILD_TEXT_MASKS": "ON", "GUI_FORMS_BUILD_AUDIO_LOOP_TRANSPORT": "ON"})
        self.assertNotIn("-DGUI_FORMS_BUILD_PREPARED_TEXT=ON", every)

    def test_every_published_build_links_plain_machine_code(self) -> None:
        # The SDK and the CI tree (the build-<sha> caches) carry no LLVM
        # bitcode (owner, 2026-11-29); GUI_FORMS_CI_LTO=1 is CI's opt-in, and
        # the last -D of a name is the one CMake keeps.
        with tempfile.TemporaryDirectory() as directory:
            build: Path = Path(directory)
            target: str
            for target in build_sdk.TARGETS:
                with self.subTest(target=target):
                    sdk: dict[str, str] = definitions(build_sdk.configure_command(
                        target, build_sdk.ROOT, build / "tree", build / "prefix", "all"))
                    self.assertEqual(sdk["GUI_FORMS_LTO"], "OFF")
            with mock.patch.dict(os.environ, {"GUI_FORMS_CI_LTO": "1"}):
                opted: dict[str, str] = definitions(ci_configure("linux", build))
            self.assertEqual(opted["GUI_FORMS_LTO"], "ON")

    def test_the_default_features_add_nothing(self) -> None:
        self.assertEqual(build_sdk.FEATURE_SETS["default"], ())


class SdkOnlyOptionTests(unittest.TestCase):
    COMMIT: str = "0123456789abcdef0123456789abcdef01234567"

    def test_macos_maps_the_source_and_build_paths_in_the_release_flags(self) -> None:
        options: dict[str, str] = definitions(build_sdk.sdk_only_options(
            "macos-arm64", Path("/src/gui_forms"), Path("/work"), self.COMMIT))
        self.assertEqual(options.pop("GUI_FORMS_SOURCE_REVISION"), self.COMMIT)
        self.assertEqual(sorted(options), ["CMAKE_CXX_FLAGS_RELEASE", "CMAKE_C_FLAGS_RELEASE",
                                           "CMAKE_OBJCXX_FLAGS_RELEASE"])
        flags: str
        for flags in options.values():
            self.assertTrue(flags.startswith(build_sdk.RELEASE_FLAGS + " "), flags)
            self.assertIn("-ffile-prefix-map=/src/gui_forms=gui_forms", flags)
            self.assertIn("-ffile-prefix-map=/work=gui_forms_build", flags)

    def test_no_language_flags_replace_the_toolchain_init(self) -> None:
        target: str
        for target in build_sdk.TARGETS:
            with self.subTest(target=target):
                options: dict[str, str] = definitions(build_sdk.sdk_only_options(
                    target, Path("/src"), Path("/work"), self.COMMIT))
                for name in ("CMAKE_C_FLAGS", "CMAKE_CXX_FLAGS", "CMAKE_OBJCXX_FLAGS"):
                    self.assertNotIn(name, options)

    def test_linux_maps_c_and_cxx_and_windows_only_names_the_revision(self) -> None:
        linux: dict[str, str] = definitions(build_sdk.sdk_only_options("linux-x64", Path("/s"), Path("/w"), ""))
        self.assertEqual(sorted(linux), ["CMAKE_CXX_FLAGS_RELEASE", "CMAKE_C_FLAGS_RELEASE"])
        windows: dict[str, str] = definitions(build_sdk.sdk_only_options("windows-x64", Path("/s"), Path("/w"),
                                                                         self.COMMIT))
        self.assertEqual(windows, {"GUI_FORMS_SOURCE_REVISION": self.COMMIT})

    def test_the_revision_comes_from_the_argument_then_the_manifest(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            source: Path = Path(directory)
            self.assertEqual(build_sdk.source_revision(source, self.COMMIT), self.COMMIT)
            self.assertEqual(build_sdk.source_revision(source, "not-a-commit"), "")
            other: str = "f" * 40
            (source / build_sdk.MANIFEST_NAME).write_text('{"revision": "' + other + '"}', encoding="utf-8")
            self.assertEqual(build_sdk.source_revision(source), other)
            self.assertEqual(build_sdk.source_revision(source, self.COMMIT), self.COMMIT)


class TargetTests(unittest.TestCase):
    def test_only_the_host_target_is_admitted(self) -> None:
        build_sdk.check_target("linux-x64", "linux-x64")
        with self.assertRaisesRegex(ValueError, "cross-compile"):
            build_sdk.check_target("windows-x64", "linux-x64")
        with self.assertRaisesRegex(ValueError, "cross-compile"):
            build_sdk.check_target("windows-arm64", "linux-arm64")
        with self.assertRaisesRegex(ValueError, "unknown target"):
            build_sdk.check_target("windows-ia64", "windows-x64")

    def test_a_windows_host_builds_either_windows_target(self) -> None:
        # windows-arm64 (owner, 2026-12-05): the x64 toolchain cross-compiles arm64, and an arm64 host
        # builds both natively or emulated.
        target: str
        host: str
        for target in ("windows-x64", "windows-arm64"):
            for host in ("windows-x64", "windows-arm64"):
                build_sdk.check_target(target, host)

    def test_the_linux_build_host_builds_macos_and_nothing_else_crosses(self) -> None:
        # Owner ruling, 2026-12-23: the Linux x64 build host builds every macOS target; no other pair
        # of hosts and targets crosses, and no Mac builds for Linux.
        build_sdk.check_target("macos-arm64", "linux-x64")
        target: str
        host: str
        for target, host in (("macos-arm64", "linux-arm64"), ("macos-arm64", "windows-x64"),
                             ("linux-x64", "macos-arm64"), ("linux-arm64", "linux-x64")):
            with self.assertRaisesRegex(ValueError, "cross-compile"):
                build_sdk.check_target(target, host)

    def test_the_native_host_ignores_the_macos_target(self) -> None:
        with mock.patch.dict(os.environ, {build_sdk.toolkit_configure.MACOS_TARGET_VARIABLE: "arm64"}):
            self.assertFalse(build_sdk.native_host().startswith("macos-") and sys.platform != "darwin")

    def test_the_host_target_is_a_known_platform_here(self) -> None:
        self.assertIn(build_sdk.host_target(), build_sdk.TARGETS + ("macos-x64",))

    def test_the_windows_target_is_named_never_guessed_from_an_emulated_machine(self) -> None:
        environment: dict[str, str] = {"HARNESS_WINDOWS_ARCH": "arm64"}
        self.assertEqual(build_sdk.toolkit_configure.windows_arch(environment), "arm64")
        environment = {"GUI_FORMS_WINDOWS_ARCH": "x64", "HARNESS_WINDOWS_ARCH": "arm64"}
        self.assertEqual(build_sdk.toolkit_configure.windows_arch(environment), "x64")
        environment = {"HARNESS_WINDOWS_NATIVE_ARCH": "ARM64"}
        self.assertEqual(build_sdk.toolkit_configure.windows_arch(environment), "arm64")
        with self.assertRaises(RuntimeError):
            build_sdk.toolkit_configure.windows_arch({"GUI_FORMS_WINDOWS_ARCH": "ia64"})

    def test_a_checkout_without_a_manifest_fetches_its_sources(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            self.assertFalse(build_sdk.vendored_sources_present(Path(directory)))


if __name__ == "__main__":
    unittest.main()
