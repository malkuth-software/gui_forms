#!/usr/bin/env python3
"""Build and install the GUI.Forms SDK from this tree for one target.

The build entry point of the source SDK (SDK_MANIFEST.json's "build"):

  python3 tools/build_sdk.py --target <platform> --prefix <dir> [--features default|all] [--revision <commit>]
                             [--jobs N] [--work <dir>]

It runs the target's own preparation (on macOS and Linux, fetching and
building the pinned CPU Skia; on Windows nothing more), configures the
toolkit without tests, builds it and installs it into --prefix. Every SDK
carries the Gallery model (GUIForms::GalleryModel, with GUIForms::Lab and
GUIForms::DemoControls), which malkuth-software/gui_forms_devkit builds the
Gallery and the other demonstrators from. The configure options are the ones tools/ci_build.py
configures CI with (tools/toolkit_configure.py, imported rather than
copied, and free of template_harness, which a source SDK does not carry), so
a consumer's SDK is the build CI tests;
test_build_sdk.py checks the two stay equal.

--features all adds every optional component a product may link on top of
that default (FEATURE_SETS): one install then serves every product, as
template_harness's lockstep build uses it.

In a source SDK archive the text sources are already in place
(SDK_MANIFEST.json lists them) and are not fetched; in a Git checkout they
are fetched as ci_build.py fetches them. --target names the platform to
build for: the host's own platform, on a Windows host either Windows target,
and on a Linux x64 host macos-arm64 (owner ruling, 2026-12-23: the Linux build
host builds every macOS target and a Mac only runs what it built). That macOS
build is toolkit_configure's macos_target: STXlib's cmake/macos-from-linux.cmake
against STXlib's generated declarations, with the runtimes STXMAC_RUNTIMES_PREFIX
names and the programs of STXMAC_LLVM_BIN; STXLIB_SOURCE, those two and
GUI_FORMS_LLVM_RUNTIME come from tools/macos_cross.py prepare (or template_harness
harness/macos_cross.py prepare), and main sets GUI_FORMS_MACOS_TARGET. The
cross build runs its build-time tools from GUI_FORMS_HOST_TOOLS_DIR
(cmake/HostTools.cmake); when that is unset they are built first, natively,
by tools/macos_cross.py host-tools --build with the Linux runtime
GUI_FORMS_HOST_LLVM_RUNTIME names (template_harness's prepare installs the
pinned one).
"""
from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
from pathlib import Path

ROOT: Path = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import toolkit_configure  # noqa: E402  (after the path insert above)

TARGETS: tuple[str, ...] = ("macos-arm64", "windows-x64", "windows-arm64", "linux-x64", "linux-arm64")
# The ci_build.py host name of each target.
TARGET_HOSTS: dict[str, str] = {"macos-arm64": "macos", "windows-x64": "windows", "windows-arm64": "windows",
                                "linux-x64": "linux", "linux-arm64": "linux"}
MANIFEST_NAME: str = "SDK_MANIFEST.json"
# Configure options added to the default (CI's) set, by --features value.
# "all" turns on each optional component a product can link that the default
# leaves out; each installs as a CMake package component:
#   GUI_FORMS_BUILD_TEXT_MASKS            GUIForms::TextMasks (inside Application)
#   GUI_FORMS_BUILD_AUDIO_LOOP_TRANSPORT  GUIForms::AudioLoopTransport (inside Audio)
# The default already builds Audio with the stx Vorbis decoder, the
# text engine (STXlib), the host's Application and the Gallery model
# (GUIForms::GalleryModel with GUIForms::Lab, GUIForms::DemoControls and
# form_compiler_lab; toolkit_configure.toolkit_options). Left out of
# "all": GUI_FORMS_BUILD_PREPARED_TEXT, a development interface that is not
# installable and changes Application's declarations for every consumer;
# the probes, benchmarks, fuzzers, diagnostics and the Windows transactional
# DIB experiment, which build programs or change behaviour rather than add
# a linkable component; and the tests.
# CMake's own Release flags for clang, which a CMAKE_<LANG>_FLAGS_RELEASE
# option replaces, so sdk_only_options repeats them.
RELEASE_FLAGS: str = "-O3 -DNDEBUG"
FEATURE_SETS: dict[str, tuple[str, ...]] = {
    "default": (),
    "all": ("-DGUI_FORMS_BUILD_TEXT_MASKS=ON", "-DGUI_FORMS_BUILD_AUDIO_LOOP_TRANSPORT=ON"),
}


def host_target() -> str:
    """The target platform of the machine this runs on. On Windows, the Windows target the build names
    (GUI_FORMS_WINDOWS_ARCH or the harness's variables, toolkit_configure.windows_arch): windows-x64 or
    windows-arm64, whichever the machine; the x64 toolchain cross-compiles arm64 on an x64 host (the
    windows-arm64 study, stage (a))."""
    result: str = toolkit_configure.host_label()
    return result


def native_host() -> str:
    """The machine's own platform, whatever GUI_FORMS_MACOS_TARGET says."""
    environment: dict[str, str] = dict(os.environ)
    environment.pop(toolkit_configure.MACOS_TARGET_VARIABLE, None)
    result: str = toolkit_configure.host_label(environment)
    return result


def check_target(target: str, host: str) -> None:
    """Raise ValueError unless target can be built on host: the host's own platform, on a Windows host
    either Windows target (the LLVM 23 toolchain emits both; main names the one chosen), or on the Linux
    x64 build host macos-arm64 (STXlib's cmake/macos-from-linux.cmake)."""
    if target not in TARGETS:
        raise ValueError(f"unknown target {target}; the targets are {', '.join(TARGETS)}")
    if target.startswith("windows-") and host.startswith("windows-"):
        return
    if target == "macos-arm64" and host == "linux-x64":
        return
    if target != host:
        raise ValueError(f"cannot build {target} on this {host} host: build_sdk.py builds only for the "
                         "host's own platform until per-target cross-compile toolchains exist")


def vendored_sources_present(source: Path) -> bool:
    """Whether source is a source SDK whose manifest's vendored sources are all in place."""
    manifest: Path = source / MANIFEST_NAME
    if not manifest.is_file():
        return False
    record: dict = json.loads(manifest.read_text(encoding="utf-8"))
    entry: dict
    for entry in record.get("third_party", []):
        if not (source / entry["path"]).is_dir():
            raise RuntimeError(f"{MANIFEST_NAME} lists {entry['path']}, which is missing")
    return True


def configure_command(target: str, source: Path, toolkit: Path, prefix: Path,
                      features: str = "default", stx_prefix: str = "", stx_package_dir: str = "") -> list[str]:
    """The configure of target's SDK: ci_build.py's options with tests and programs off, plus features' options.

    stx_prefix links an stx package built elsewhere and compiles nothing of
    stx; stx_package_dir is where the package is built and reused
    (toolkit_configure.stx_options).
    """
    host: str = TARGET_HOSTS[target]
    command: list[str] = ["cmake", "-S", str(source), "-B", str(toolkit), "-G", "Ninja",
                          *toolkit_configure.toolkit_options(source, prefix, False),
                          *toolkit_configure.host_options(host), *FEATURE_SETS[features],
                          *toolkit_configure.stx_options(stx_prefix, stx_package_dir)]
    # A source SDK carries stx at stx.lock's commit (package_sdk.py), so the
    # configure builds from it instead of fetching it.
    vendored_stx: Path = source / "stx"
    if (vendored_stx / "CMakeLists.txt").is_file():
        command.append("-DFETCHCONTENT_SOURCE_DIR_GUI_FORMS_STX=" + str(vendored_stx))
    return command


def source_revision(source: Path, given: str = "") -> str:
    """The 40-hex commit source is: given, else SDK_MANIFEST.json's revision (a source SDK), else the checkout's HEAD.

    Empty when none is known (an exported tree without a manifest); the
    install then writes no docs/api/REVISION, which the devkit's Pocket
    Reference needs, so build() says so.
    """
    candidates: list[str] = [given]
    manifest: Path = source / MANIFEST_NAME
    if manifest.is_file():
        candidates.append(str(json.loads(manifest.read_text(encoding="utf-8")).get("revision") or ""))
    head: subprocess.CompletedProcess = subprocess.run(["git", "-C", str(source), "rev-parse", "HEAD"],
                                                       capture_output=True, text=True, check=False)
    if head.returncode == 0:
        candidates.append(head.stdout.strip())
    candidate: str
    for candidate in candidates:
        if len(candidate) == 40 and all(character in "0123456789abcdef" for character in candidate):
            return candidate
    return ""


def sdk_only_options(target: str, source: Path, work: Path, revision: str) -> list[str]:
    """What an SDK's configure adds to CI's (configure_command): the source revision and the path maps.

    GUI_FORMS_SOURCE_REVISION names the commit in docs/api/REVISION (the
    install falls back to the checkout's HEAD, which an exported tree lacks).
    On macOS and Linux, -ffile-prefix-map rewrites the source and build
    directories in __FILE__ and debug paths, so the static libraries carry no
    build-machine paths into the programs that link them. The maps go in the
    Release flags, with CMake's own Release flags repeated, not in
    CMAKE_<LANG>_FLAGS: an option for the latter replaces the toolchain's
    CMAKE_<LANG>_FLAGS_INIT (cmake/llvm.cmake's libc++ selection), as
    tools/profile_cache.py notes. cmake/Stx.cmake forwards the Release flags
    to the stx package, so its sources, fetched under work, are mapped too.
    """
    options: list[str] = []
    if revision:
        options.append("-DGUI_FORMS_SOURCE_REVISION=" + revision)
    host: str = TARGET_HOSTS[target]
    if host in ("macos", "linux"):
        maps: str = (f"-ffile-prefix-map={source.as_posix()}=gui_forms "
                     f"-ffile-prefix-map={work.as_posix()}=gui_forms_build")
        languages: list[str] = ["C", "CXX", "OBJCXX"] if host == "macos" else ["C", "CXX"]
        language: str
        for language in languages:
            options.append(f"-DCMAKE_{language}_FLAGS_RELEASE={RELEASE_FLAGS} {maps}")
    return options


def host_tools(jobs: int) -> str:
    """GUI_FORMS_HOST_TOOLS_DIR for a macOS build on the Linux build host: the environment's, else the
    folders tools/macos_cross.py host-tools --build makes, natively, with the Linux runtime
    GUI_FORMS_HOST_LLVM_RUNTIME names."""
    given: str = os.environ.get("GUI_FORMS_HOST_TOOLS_DIR", "")
    if given:
        return given
    runtime: str = os.environ.get("GUI_FORMS_HOST_LLVM_RUNTIME", "")
    if not runtime:
        raise RuntimeError("a macOS SDK on the Linux build host needs GUI_FORMS_HOST_TOOLS_DIR, or "
                           "GUI_FORMS_HOST_LLVM_RUNTIME (the Linux runtime) to build the build-time tools")
    environment: dict[str, str] = dict(os.environ, GUI_FORMS_LLVM_RUNTIME=runtime)
    environment.pop(toolkit_configure.MACOS_TARGET_VARIABLE, None)
    environment.pop("GITHUB_ENV", None)
    completed: subprocess.CompletedProcess = subprocess.run(
        [sys.executable, "-B", str(ROOT / "tools" / "macos_cross.py"), "host-tools", "--build", "--jobs", str(jobs)],
        env=environment, check=True, capture_output=True, text=True)
    sys.stdout.write(completed.stdout)
    prefix: str = "macos_cross: GUI_FORMS_HOST_TOOLS_DIR="
    line: str
    for line in completed.stdout.splitlines():
        if line.startswith(prefix):
            return line[len(prefix):]
    raise RuntimeError("tools/macos_cross.py host-tools named no GUI_FORMS_HOST_TOOLS_DIR")


def build(target: str, prefix: Path, jobs: int, work: Path, features: str = "default",
          stx_prefix: str = "", stx_package_dir: str = "", revision: str = "") -> None:
    """Prepare, configure, build and install target's SDK with features into prefix, using work for the build trees."""
    work.mkdir(parents=True, exist_ok=True)
    toolkit: Path = work / "gui-forms"
    toolkit_configure.prepare_host(ROOT, not vendored_sources_present(ROOT))
    commit: str = source_revision(ROOT, revision)
    if not commit:
        print("build_sdk.py: no source revision (not a checkout, no SDK_MANIFEST.json, no --revision): the SDK "
              "gets no docs/api/REVISION", file=sys.stderr, flush=True)
    cross: list[str] = []
    if toolkit_configure.macos_target():
        cross.append("-DGUI_FORMS_HOST_TOOLS_DIR=" + host_tools(jobs))
    toolkit_configure.run(*configure_command(target, ROOT, toolkit, prefix, features, stx_prefix, stx_package_dir),
                          *sdk_only_options(target, ROOT, work, commit), *cross)
    toolkit_configure.run("cmake", "--build", toolkit, "--parallel", jobs)
    # Windows: the installed DLLs and programs drop their COFF symbol tables
    # (tools/ci_build.py, build_toolkit).
    install_command: list[str] = ["cmake", "--install", str(toolkit)]
    if target.startswith("windows"):
        install_command.append("--strip")
    toolkit_configure.run(*install_command)
    print(f"GUI.Forms SDK for {target} installed in {prefix}", flush=True)


def main(argv: list[str] | None = None) -> int:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--target", required=True, help="the platform to build for: " + ", ".join(TARGETS))
    parser.add_argument("--prefix", type=Path, required=True, help="where to install the SDK")
    parser.add_argument("--features", choices=tuple(FEATURE_SETS), default="default",
                        help="default: CI's components; all: also every optional component a product may "
                             "link (the text masks and the audio loop transport)")
    parser.add_argument("--stx-prefix", default=os.environ.get("GUI_FORMS_STX_PREFIX", ""),
                        help="an stx package built earlier (a configure's GUI_FORMS_STX_PACKAGE_DIR) to link "
                             "as is, compiling nothing of stx (default: $GUI_FORMS_STX_PREFIX)")
    parser.add_argument("--stx-package-dir", default=os.environ.get("GUI_FORMS_STX_PACKAGE_DIR", ""),
                        help="where the stx package is built and reused while its inputs are unchanged "
                             "(default: $GUI_FORMS_STX_PACKAGE_DIR, else the build tree)")
    parser.add_argument("--revision", default=os.environ.get("GUI_FORMS_SOURCE_REVISION", ""),
                        help="the 40-hex commit this source is, for docs/api/REVISION, when the tree is not a "
                             "checkout (default: $GUI_FORMS_SOURCE_REVISION, else SDK_MANIFEST.json, else HEAD)")
    parser.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    parser.add_argument("--work", type=Path, default=None,
                        help="the build directory (default: .build/sdk-<target> in this tree)")
    args: argparse.Namespace = parser.parse_args(argv)
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    try:
        check_target(args.target, native_host())
    except ValueError as error:
        parser.error(str(error))
    if args.target.startswith("macos-") and native_host().startswith("linux-"):
        # toolkit_configure.toolchain_options reads the macOS target from here, and refuses the
        # configure until macos_cross.py prepare has set the cross settings.
        os.environ[toolkit_configure.MACOS_TARGET_VARIABLE] = args.target.split("-", 1)[1]
        unset: list[str] = [name for name in toolkit_configure.MACOS_CROSS_SETTINGS if not os.environ.get(name)]
        if unset:
            parser.error("a macos-arm64 SDK on the Linux build host needs " + ", ".join(unset)
                         + " (tools/macos_cross.py prepare)")
    if args.target.startswith("windows-"):
        # The toolchain file and toolkit_configure read the Windows target from here.
        os.environ["GUI_FORMS_WINDOWS_ARCH"] = args.target.split("-", 1)[1]
    work: Path = args.work if args.work is not None else ROOT / ".build" / ("sdk-" + args.target)
    try:
        build(args.target, args.prefix.resolve(), args.jobs, work.resolve(), args.features,
              args.stx_prefix, args.stx_package_dir, args.revision)
    except subprocess.CalledProcessError as error:
        print(f"build_sdk.py: a step failed: {error}", file=sys.stderr)
        if error.stdout or error.stderr:
            print((error.stdout or "") + (error.stderr or ""), file=sys.stderr)
        return 1
    except RuntimeError as error:
        print(f"build_sdk.py: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
