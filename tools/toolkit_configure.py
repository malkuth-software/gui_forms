#!/usr/bin/env python3
"""The toolkit's configure options and host preparation, without the harness.

tools/ci_build.py (CI, through template_harness) and tools/build_sdk.py (a
consumer's build of the source SDK, which carries no harness) configure
GUI.Forms with these, so the SDK a consumer builds is the build CI tests.
This module therefore imports nothing from template_harness: run and the
pinned-checkout check are its own, and match harness/ci_build_steps.py's.
"""
from __future__ import annotations
import os
from pathlib import Path
import platform
import shutil
import subprocess


def run(*arguments: str | Path | int) -> None:
    command: list[str] = []
    argument: str | Path | int
    for argument in arguments:
        command.append(str(argument))
    print(' '.join(command), flush=True)
    subprocess.run(command, check=True)


def configure_kept(tree: Path, *command: str | Path | int) -> None:
    """Configure a build tree that is kept between builds so that it then holds what a fresh tree would.

    Before: CMakeCache.txt and the compiler and system CMake detected
    (CMakeFiles/<version>/) go, so a changed default, or an option no longer
    given, is read as a fresh tree reads it. The objects and Ninja's log
    stay, so the same commands rebuild nothing. (cmake --fresh removes all of
    CMakeFiles/, objects too.) After: `ninja -t cleandead` removes what Ninja
    built and the new graph no longer makes. template_harness's tapeout.py
    does the same to an application's tree (forget_configuration,
    drop_dead_outputs); this module imports nothing of the harness.
    """
    (tree / "CMakeCache.txt").unlink(missing_ok=True)
    detected: Path
    for detected in sorted(tree.glob("CMakeFiles/*/CMakeSystem.cmake")):
        shutil.rmtree(detected.parent)
    run(*command)
    program: str = "ninja"
    line: str
    for line in (tree / "CMakeCache.txt").read_text(encoding="utf-8", errors="replace").splitlines():
        if line.startswith("CMAKE_MAKE_PROGRAM:"):
            program = line.partition("=")[2]
    run(program, "-C", tree, "-t", "cleandead")


HOST_OPTION_NAMES: dict[str, str] = {'WINDOWS': 'windows', 'MACOS': 'macos', 'LINUX': 'linux'}

# The FreeBSD targets (owner, 2026-12-15: FreeBSD as a target, the Raspberry Pi 4 its first test host),
# named by GUI_FORMS_FREEBSD_TARGET. FreeBSD runs the X11 host (GUI_FORMS_ENABLE_LINUX_HOST) once its
# sysroot carries X11, ATK and GIO, which GUI_FORMS_FREEBSD_X11=1 says; the appliance's base has none.
FREEBSD_ARCHES: tuple[str, ...] = ('x64', 'arm64')
FREEBSD_TARGET_VARIABLE: str = 'GUI_FORMS_FREEBSD_TARGET'
FREEBSD_X11_VARIABLE: str = 'GUI_FORMS_FREEBSD_X11'
# The macOS target of a build on the Linux build host (owner ruling, 2026-12-23: in CI the NUC builds
# every macOS target, GitHub's Macs only run what it built), named by GUI_FORMS_MACOS_TARGET: STXlib's
# cmake/macos-from-linux.cmake from the STXlib checkout STXLIB_SOURCE names (the commit stx pins), with
# the runtimes STXMAC_RUNTIMES_PREFIX names and the programs of STXMAC_LLVM_BIN (the pinned clang and the
# gf1 ld64.lld); tools/macos_cross.py prepare sets all four.
MACOS_ARCHES: tuple[str, ...] = ('arm64',)
MACOS_TARGET_VARIABLE: str = 'GUI_FORMS_MACOS_TARGET'
MACOS_CROSS_SETTINGS: tuple[str, ...] = ('STXLIB_SOURCE', 'STXMAC_RUNTIMES_PREFIX', 'STXMAC_LLVM_BIN')
# The framebuffer host (GUI_FORMS_ENABLE_FRAMEBUFFER_HOST; docs/user/running-on-a-framebuffer.md) on a
# Linux or FreeBSD build when GUI_FORMS_FRAMEBUFFER=1: off by default, so no CI build carries a host
# whose programs take the console.
FRAMEBUFFER_VARIABLE: str = 'GUI_FORMS_FRAMEBUFFER'

# The Windows targets (owner, 2026-12-05, the windows-arm64 study): x64
# (x86_64-pc-windows-msvc) and arm64 (aarch64-pc-windows-msvc).
WINDOWS_ARCHES: tuple[str, ...] = ('x64', 'arm64')
# Where the Windows target is named, first first: the GUI.Forms toolchain's
# own variable, the harness's (CI sets it for every Windows job), then the
# host's native machine as the harness recorded it.
WINDOWS_ARCH_VARIABLES: tuple[str, ...] = ('GUI_FORMS_WINDOWS_ARCH', 'HARNESS_WINDOWS_ARCH',
                                           'HARNESS_WINDOWS_NATIVE_ARCH')


def windows_arch(environment: dict[str, str] | None = None) -> str:
    """The Windows target of a build on Windows: the first of WINDOWS_ARCH_VARIABLES that is set, else
    the machine Python reports. Never only platform.machine(): on an arm64 host an x64 Python runs under
    emulation and reports AMD64."""
    values: dict[str, str] = dict(os.environ) if environment is None else environment
    name: str
    for name in WINDOWS_ARCH_VARIABLES:
        value: str = values.get(name, '').strip().lower()
        if value:
            if value not in WINDOWS_ARCHES:
                raise RuntimeError(f'{name} is x64 or arm64, not {value}')
            return value
    result: str = 'arm64' if platform.machine().lower() in ('arm64', 'aarch64') else 'x64'
    return result


def freebsd_target(environment: dict[str, str] | None = None) -> str:
    """A FreeBSD build's target, x64 or arm64, or '' for a build for this machine's own system.

    FreeBSD is only cross-compiled, on the Linux build host (cmake/llvm-freebsd.cmake; template_harness
    runner/freebsd-pi: the NUC compiles, the FreeBSD test hosts run): GUI_FORMS_FREEBSD_TARGET names it."""
    values: dict[str, str] = dict(os.environ) if environment is None else environment
    value: str = values.get(FREEBSD_TARGET_VARIABLE, '').strip().lower()
    if value and value not in FREEBSD_ARCHES:
        raise RuntimeError(f'{FREEBSD_TARGET_VARIABLE} is x64 or arm64, not {value}')
    return value


def macos_target(environment: dict[str, str] | None = None) -> str:
    """A macOS build's target on the Linux build host, arm64, or '' for a build for this machine's own
    system (GUI_FORMS_MACOS_TARGET; cross-compiled only from Linux)."""
    values: dict[str, str] = dict(os.environ) if environment is None else environment
    value: str = values.get(MACOS_TARGET_VARIABLE, '').strip().lower()
    if value and value not in MACOS_ARCHES:
        raise RuntimeError(f'{MACOS_TARGET_VARIABLE} is arm64, not {value}')
    return value


def host_name(environment: dict[str, str] | None = None) -> str:
    """The host family a build is for, the key of host_options: macos, linux, windows, or freebsd when
    freebsd_target names one; macos when macos_target names one."""
    if freebsd_target(environment):
        return 'freebsd'
    if macos_target(environment):
        return 'macos'
    systems: dict[str, str] = {'Darwin': 'macos', 'Linux': 'linux', 'Windows': 'windows'}
    return systems[platform.system()]


def host_label(environment: dict[str, str] | None = None) -> str:
    """This build's platform label (macos-arm64, linux-x64, linux-arm64, windows-x64, windows-arm64,
    freebsd-x64, freebsd-arm64): on Windows and for FreeBSD the target's (windows_arch, freebsd_target),
    elsewhere the machine's."""
    target: str = freebsd_target(environment)
    if target:
        return 'freebsd-' + target
    if macos_target(environment):
        return 'macos-' + macos_target(environment)
    systems: dict[str, str] = {'Darwin': 'macos', 'Linux': 'linux', 'Windows': 'windows'}
    system: str = systems.get(platform.system(), platform.system().lower())
    if system == 'windows':
        return 'windows-' + windows_arch(environment)
    architecture: str = 'arm64' if platform.machine().lower() in ('arm64', 'aarch64') else 'x64'
    return system + '-' + architecture


def prepare_host(source: Path, fetch_text: bool) -> None:
    """Prepare what a host's configure reads, before configuring source.

    Nothing is fetched here any more: the renderer (stx_skia) is in the stx
    repository, and the text code is STXlib's, which stx pins (FreeType left
    on 2026-11-16). cmake/Stx.cmake builds stx into the stx package at
    stx.lock's commit during the configure, or links already built (a source
    SDK carries the source, tools/build_sdk.py). fetch_text is kept for the
    callers and has no effect.
    """
    del source, fetch_text


def host_options(host: str) -> list[str]:
    """The configure options that select host's native host and renderer.

    Every host builds the Skia adapters on stx_skia (from the stx package) and uses the
    text engine (STXlib). freebsd builds the X11 host when FREEBSD_X11_VARIABLE is 1, else none:
    the library, its offscreen raster and the surface host, which the FreeBSD test hosts run.
    linux and freebsd add the framebuffer host when FRAMEBUFFER_VARIABLE is 1.
    """
    options: list[str] = []
    native: str = host
    if host == 'freebsd':
        native = 'linux' if os.environ.get(FREEBSD_X11_VARIABLE) == '1' else ''
    name: str
    for name in HOST_OPTION_NAMES:
        enabled: str = 'OFF'
        if HOST_OPTION_NAMES[name] == native:
            enabled = 'ON'
        options.append(f'-DGUI_FORMS_ENABLE_{name}_HOST={enabled}')
    framebuffer: bool = host in ('linux', 'freebsd') and os.environ.get(FRAMEBUFFER_VARIABLE) == '1'
    options.append('-DGUI_FORMS_ENABLE_FRAMEBUFFER_HOST=' + ('ON' if framebuffer else 'OFF'))
    options.extend(['-DGUI_FORMS_ENABLE_SKIA=ON'])
    return options


def stx_options(stx_prefix: str, stx_package_dir: str) -> list[str]:
    """The configure options that choose the stx package a build links (cmake/Stx.cmake).

    stx_prefix names a package built elsewhere, linked as is with nothing
    fetched or compiled; otherwise stx_package_dir names where the package is
    built and reused while its stamp matches (CI restores it there from a
    cache). Both empty: the package is built in the build tree. Paths are
    passed with forward slashes, which CMake reads on every host.
    """
    options: list[str] = []
    if stx_prefix:
        options.append('-DGUI_FORMS_STX_PREFIX=' + Path(stx_prefix).resolve().as_posix())
    elif stx_package_dir:
        options.append('-DGUI_FORMS_STX_PACKAGE_DIR=' + Path(stx_package_dir).resolve().as_posix())
    return options


OWN_RUNTIME_SETTINGS: tuple[str, ...] = ('GUI_FORMS_OWN_RUNTIME_SOURCE', 'GUI_FORMS_OWN_RUNTIME_PREFIX',
                                         'GUI_FORMS_LIBCXX_PREFIX')


def toolchain_options(source: Path) -> list[str]:
    """The toolchain file and its settings for this host.

    Linux and macOS: cmake/llvm.cmake. macOS from Linux (macos_target): STXlib's
    cmake/macos-from-linux.cmake with the MACOS_CROSS_SETTINGS. FreeBSD (freebsd_target, cross-compiled on Linux):
    cmake/llvm-freebsd.cmake with GUI_FORMS_FREEBSD_TARGET. Windows: x86_64-pc-windows-msvc or
    aarch64-pc-windows-msvc (GUI_FORMS_WINDOWS_ARCH, windows_arch) with STXlib's runtime (cmake/llvm-windows-msvc.cmake with
    GUI_FORMS_MSVC_RUNTIME=OWN; owner, 2026-11-24: no MinGW, Visual C++
    tools or Windows SDK), whose three locations tools/own_runtime.py build
    prints and sets in the environment. CI (GITHUB_ACTIONS) also writes a
    link map beside every image, which own_runtime.py evidence reads.
    """
    if macos_target():
        if platform.system() != 'Linux':
            raise RuntimeError('a macOS cross build runs on the Linux build host (STXlib cmake/macos-from-linux.cmake)')
        unset: list[str] = [name for name in MACOS_CROSS_SETTINGS if not os.environ.get(name)]
        if unset:
            raise RuntimeError('the macOS cross build needs ' + ', '.join(unset) + ': run tools/macos_cross.py prepare')
        stxlib: Path = Path(os.environ['STXLIB_SOURCE'])
        return ['-DCMAKE_TOOLCHAIN_FILE=' + (stxlib / 'cmake/macos-from-linux.cmake').as_posix(),
                '-DSTXMAC_ARCH=' + macos_target(),
                '-DSTXMAC_RUNTIMES_PREFIX=' + os.environ['STXMAC_RUNTIMES_PREFIX'],
                '-DSTXMAC_LLVM_BIN=' + os.environ['STXMAC_LLVM_BIN'],
                '-DFETCHCONTENT_SOURCE_DIR_STXLIB=' + stxlib.as_posix()]
    target: str = freebsd_target()
    if target:
        if platform.system() != 'Linux':
            raise RuntimeError('a FreeBSD build is cross-compiled on the Linux build host (cmake/llvm-freebsd.cmake)')
        return ['-DCMAKE_TOOLCHAIN_FILE=' + str(source / 'cmake/llvm-freebsd.cmake'),
                '-DGUI_FORMS_FREEBSD_TARGET=' + target]
    if platform.system() != 'Windows':
        return ['-DCMAKE_TOOLCHAIN_FILE=' + str(source / 'cmake/llvm.cmake')]
    missing: list[str] = [name for name in OWN_RUNTIME_SETTINGS if not os.environ.get(name)]
    if missing:
        raise RuntimeError('the Windows build links STXlib\'s own runtime: run tools/own_runtime.py build and '
                           'set ' + ', '.join(missing))
    options: list[str] = ['-DCMAKE_TOOLCHAIN_FILE=' + (source / 'cmake/llvm-windows-msvc.cmake').as_posix(),
                          '-DGUI_FORMS_MSVC_RUNTIME=OWN', '-DGUI_FORMS_WINDOWS_ARCH=' + windows_arch()]
    name: str
    for name in OWN_RUNTIME_SETTINGS:
        options.append(f'-D{name}=' + Path(os.environ[name]).as_posix())
    if os.environ.get('GITHUB_ACTIONS') == 'true':
        options.append('-DGUI_FORMS_LINK_MAP=ON')
    return options


# The optional components the published SDK carries on top of toolkit_options,
# each installed as a CMake package component a product may request:
#   GUI_FORMS_BUILD_TEXT_MASKS            GUIForms::TextMasks (inside Application)
#   GUI_FORMS_BUILD_AUDIO_LOOP_TRANSPORT  GUIForms::AudioLoopTransport (inside Audio)
# CI's tree, which native.yml publishes as the build-<sha> SDK on every
# platform, configures with them (tools/ci_build.py), and so does
# tools/build_sdk.py --features all: there is one tapeout, and it serves
# every application, so a consumer never finds a component missing from it
# (tools/sdk_components.py checks the installed SDK). Neither is portable
# code that one host lacks: both build wherever the audio service does.
FEATURE_OPTIONS: tuple[str, ...] = ('-DGUI_FORMS_BUILD_TEXT_MASKS=ON', '-DGUI_FORMS_BUILD_AUDIO_LOOP_TRANSPORT=ON')


def toolkit_options(source: Path, prefix: Path, tests: bool, toolchain: list[str] | None = None) -> list[str]:
    """The configure options every toolkit build shares, ahead of host_options.

    One Release build with the pinned LLVM toolchain (toolchain_options), position-
    independent code, the audio service with the stx Vorbis decoder, and
    prefix as the install prefix. Every build installs the Gallery model
    with the lab and demonstration controls (the GalleryControls,
    GalleryGraphics, Lab and DemoControls components), which
    malkuth-software/gui_forms_devkit builds the two Gallery programs and
    the other demonstrators from. tests switches the test
    cache (cmake/TestCache.cmake: the tree described for
    malkuth-software/gui_forms_tests, which holds the test suite and builds
    against it). tools/build_sdk.py configures with these too (tests off),
    so the SDK a consumer builds is this build.

    Every build here links plain machine code (GUI_FORMS_LTO=OFF; owner,
    2026-11-29): the SDK, the CI tree and the build-<sha> caches are what
    consumers link, and archives of LLVM bitcode made each consumer redo the
    toolkit's code generation at every link. Link-time optimisation is a
    program's own opt-in for its final release build (docs/user/consume-the-sdk.md).
    The option is given explicitly, so a build tree cached when it defaulted
    to ON is corrected too.

    A build for the test cache is a reference and conformance build: it compiles with
    the reference arithmetic (GUI_FORMS_REFERENCE_ARITHMETIC, no floating-
    point contraction; owner, 2026-11-16), which the engine gate, the
    pixel-hash tests and the cross-host comparisons pin. A build without
    tests (the SDK, profiling) is a deployment build and leaves contraction
    on.

    toolchain replaces this host's toolchain options: tools/build_sdk.py's
    cross builds name their own toolchain file.
    """
    selected: list[str] = toolchain_options(source) if toolchain is None else toolchain
    tests_option: str = 'ON' if tests else 'OFF'
    return ['-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_INSTALL_LIBDIR=lib', *selected,
            '-DCMAKE_POSITION_INDEPENDENT_CODE=ON', '-DGUI_FORMS_LTO=OFF', '-DGUI_FORMS_BUILD_GALLERY_MODEL=ON',
            '-DGUI_FORMS_INSTALL_GALLERY_MODEL=ON', '-DGUI_FORMS_INSTALL_LAB=ON',
            f'-DGUI_FORMS_TEST_CACHE={tests_option}', f'-DGUI_FORMS_REFERENCE_ARITHMETIC={tests_option}',
            '-DGUI_FORMS_BUILD_AUDIO=ON', f'-DCMAKE_INSTALL_PREFIX={prefix}']


if __name__ == '__main__':
    # `toolkit_configure.py toolchain` prints this host's toolchain options
    # (toolchain_options) for a workflow's own configure line.
    import sys
    if sys.argv[1:] != ['toolchain']:
        raise SystemExit('usage: toolkit_configure.py toolchain')
    print(' '.join(toolchain_options(Path(__file__).resolve().parents[1])))
