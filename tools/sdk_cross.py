"""The cross half of tools/build_sdk.py: which toolchain file builds a target on
any host, what each needs, and the build-time tools a cross build runs.

One route a target, the same on every building host, so two hosts with the
same inputs write the same bytes:

  linux-x64, linux-arm64      cmake/llvm-linux.cmake over a sysroot and the
                              target's static runtime (template_harness's
                              linux_sysroot.py and build_linux_runtimes.py)
  macos-arm64                 STXlib's cmake/macos-from-linux.cmake over its
                              generated macOS declarations
  windows-x64, windows-arm64  cmake/llvm-windows-msvc.cmake with STXlib's own
                              runtime

The macOS and Windows runtimes are tools/cross_runtime.py's: given with
--target-runtime, or else built here.

Each input is an option; an option left out is read from the variables the
route's own toolchain and its CI preparation already name (ROUTE_VARIABLES):
for macOS, STXMAC_LLVM_BIN and STXMAC_RUNTIMES_PREFIX, which STXlib's
cmake/macos-from-linux.cmake reads and both GUI.Forms' tools/macos_cross.py
prepare and template_harness's harness/macos_cross.py prepare write. The
build-time tools are given with --host-tools, or built here first
(ensure_host_tools) when --host-runtime names this host's own runtime.

No route reads the building machine's own libraries, headers or SDK. Like
build_sdk.py this imports nothing from template_harness.
"""
from __future__ import annotations

import argparse
from dataclasses import dataclass, replace
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

import cross_runtime
import own_runtime
import toolkit_configure

LINUX_TARGETS: dict[str, str] = {'linux-x64': 'x64', 'linux-arm64': 'arm64'}
MACOS_TARGETS: dict[str, str] = cross_runtime.MACOS_TARGETS
WINDOWS_TARGETS: dict[str, str] = cross_runtime.WINDOWS_TARGETS
# The programs a cross build runs (cmake/HostTools.cmake) and this
# repository's targets for them; the stx package brings the other two.
TOOL_TARGETS: tuple[str, ...] = ('gui_forms_stock_icon_generator', 'gui_forms_form_compiler',
                                 'gui_forms_form_compiler_lab', 'gui_forms_theme_check', 'gui_forms_icon_tool',
                                 'gui_forms_helpbook_compiler')
STX_TOOLS: tuple[str, ...] = ('stx_fontpack_tool', 'stx_svg_pack')
GENERATED_NAME: str = 'generated.json'
GENERATED_SCHEMA: int = 1
# Outputs of custom commands that are not generated text or data: programs
# and libraries, which the SDK's own files show, and a build's bookkeeping.
NOT_GENERATED: tuple[str, ...] = ('.a', '.lib', '.o', '.obj', '.exe', '.dll', '.so', '.dylib', '.stamp', '.map',
                                  '.pdb', '.d')


@dataclass(frozen=True)
class Inputs:
    """What a cross build reads beside this checkout; an empty path was not given."""
    llvm_bin: Path | None
    host_tools: Path | None
    stxlib: Path | None
    sysroot: Path | None
    runtime: Path | None
    target_runtime: Path | None = None
    host_runtime: Path | None = None


# The variables an input is read from when its option is not given, by route, first first. A route's own
# toolchain names them (STXlib cmake/macos-from-linux.cmake reads STXMAC_LLVM_BIN and STXMAC_RUNTIMES_PREFIX),
# so a job that prepared that toolchain needs no option of ours.
ROUTE_VARIABLES: dict[str, dict[str, tuple[str, ...]]] = {
    'llvm_bin': {'linux': ('LLVM_BIN',), 'macos': ('LLVM_BIN', 'STXMAC_LLVM_BIN'), 'windows': ('LLVM_BIN',)},
    'target_runtime': {'linux': (), 'macos': ('STXMAC_RUNTIMES_PREFIX',), 'windows': ()},
}


def route_of(target: str) -> str:
    """The route a target is built by: linux, macos or windows."""
    if target in LINUX_TARGETS:
        return 'linux'
    if target in MACOS_TARGETS:
        return 'macos'
    if target in WINDOWS_TARGETS:
        return 'windows'
    raise ValueError(f'no cross route builds {target}')


def route_value(field: str, target: str, environment: dict[str, str]) -> str:
    """The first of target's route's variables for field that is set, or ''."""
    if not target:
        return ''
    name: str
    for name in ROUTE_VARIABLES[field][route_of(target)]:
        value: str = environment.get(name, '')
        if value:
            return value
    return ''


def add_arguments(parser: argparse.ArgumentParser) -> None:
    group: argparse._ArgumentGroup = parser.add_argument_group('cross builds (sdk_cross.py)')
    group.add_argument('--llvm-bin', default='',
                       help="the pinned LLVM's bin directory (default: $LLVM_BIN, for macOS also $STXMAC_LLVM_BIN, "
                            "else clang's on PATH)")
    group.add_argument('--host-tools', default=os.environ.get('GUI_FORMS_HOST_TOOLS_DIR', ''),
                       help='the prefix --part tools installed into (default: $GUI_FORMS_HOST_TOOLS_DIR)')
    group.add_argument('--stxlib', default=os.environ.get('STXLIB_SOURCE', ''),
                       help='an STXlib checkout at the commit stx pins (default: $STXLIB_SOURCE)')
    group.add_argument('--sysroot', default=os.environ.get('GUI_FORMS_LINUX_SYSROOT', ''),
                       help="a Linux target's sysroot (default: $GUI_FORMS_LINUX_SYSROOT)")
    group.add_argument('--runtime', default=os.environ.get('GUI_FORMS_LLVM_RUNTIME', ''),
                       help="a Linux target's static C++ runtime, or for --part tools the host's "
                            '(default: $GUI_FORMS_LLVM_RUNTIME)')
    group.add_argument('--target-runtime', default='',
                       help="a macOS or Windows target's runtime that cross_runtime.py built (default: for macOS "
                            '$STXMAC_RUNTIMES_PREFIX, else build it here)')
    group.add_argument('--host-runtime', default=os.environ.get('GUI_FORMS_HOST_LLVM_RUNTIME', ''),
                       help="this host's own runtime, with which the build-time tools are built here first when "
                            '--host-tools is not given (default: $GUI_FORMS_HOST_LLVM_RUNTIME)')


def given_path(value: str) -> Path | None:
    result: Path | None = Path(value).resolve() if value else None
    return result


def inputs_of(arguments: argparse.Namespace, environment: dict[str, str] | None = None) -> Inputs:
    """The inputs the options name, each left out read from its route's variables (route_value)."""
    values: dict[str, str] = dict(os.environ) if environment is None else environment
    target: str = getattr(arguments, 'target', '') or ''
    llvm_bin: Path | None = given_path(arguments.llvm_bin or route_value('llvm_bin', target, values))
    if llvm_bin is None:
        clang: str | None = shutil.which('clang')
        llvm_bin = Path(clang).resolve().parent if clang is not None else None
    result: Inputs = Inputs(llvm_bin, given_path(arguments.host_tools), given_path(arguments.stxlib),
                            given_path(arguments.sysroot), given_path(arguments.runtime),
                            given_path(arguments.target_runtime or route_value('target_runtime', target, values)),
                            given_path(getattr(arguments, 'host_runtime', '') or ''))
    return result


def host_refusal(target: str, host: str) -> str:
    """Why no toolchain file here builds target on host, or '' when one does."""
    if target in LINUX_TARGETS and host.startswith('windows-'):
        return ("cmake/llvm-linux.cmake reads the sysroot's packages through a ':'-separated pkg-config path, which "
                'a Windows host splits at the drive letter; build it on Linux or a Mac')
    return ''


def check_inputs(target: str, inputs: Inputs) -> None:
    """Raise ValueError naming every input target's route needs and was not given."""
    missing: list[str] = []
    if inputs.llvm_bin is None or not inputs.llvm_bin.is_dir():
        missing.append("--llvm-bin (the pinned LLVM's bin directory)")
    if (inputs.host_tools is None or not inputs.host_tools.is_dir()) and not runtime_present(inputs.host_runtime):
        missing.append('--host-tools (a prefix build_sdk.py --part tools made on this host), or --host-runtime '
                       "(this host's own runtime, to build them here first)")
    if inputs.stxlib is None or not (inputs.stxlib / 'cmake').is_dir():
        missing.append('--stxlib (an STXlib checkout at the commit stx pins)')
    if target in LINUX_TARGETS:
        if inputs.sysroot is None or not (inputs.sysroot / 'usr/include').is_dir():
            missing.append(f"--sysroot (a {target} sysroot, template_harness harness/linux_sysroot.py)")
        if inputs.runtime is None or not (inputs.runtime / 'include/c++/v1').is_dir():
            missing.append(f"--runtime (the {target} runtime, template_harness harness/build_linux_runtimes.py)")
    elif inputs.target_runtime is not None and not (inputs.target_runtime / cross_runtime.required_file(target)).is_file():
        missing.append(f"--target-runtime with {cross_runtime.required_file(target)} (tools/cross_runtime.py --target "
                       f'{target})')
    if missing:
        raise ValueError(f'{target} is a cross build and needs ' + '; '.join(missing))


def runtime_present(runtime: Path | None) -> bool:
    """Whether runtime is a C++ runtime prefix (its libc++ headers are there)."""
    result: bool = runtime is not None and (runtime / 'include/c++/v1').is_dir()
    return result


def ensure_host_tools(host: str, source: Path, work: Path, inputs: Inputs, jobs: int) -> Inputs:
    """inputs with host tools: the given ones, or this host's, built under work with inputs.host_runtime.

    The tools build sets its own environment (build_tools); the cross build's
    is restored after it."""
    if inputs.host_tools is not None and inputs.host_tools.is_dir():
        return inputs
    prefix: Path = work / 'host-tools'
    saved: dict[str, str] = dict(os.environ)
    try:
        build_tools(host, source, prefix, work / 'host-tools-build',
                    replace(inputs, runtime=inputs.host_runtime, sysroot=None, target_runtime=None), jobs)
    finally:
        os.environ.clear()
        os.environ.update(saved)
    result: Inputs = replace(inputs, host_tools=prefix)
    return result


def prepare_linux(target: str, source: Path, inputs: Inputs) -> list[str]:
    values: dict[str, str] = {'GUI_FORMS_LINUX_TARGET': LINUX_TARGETS[target],
                              'GUI_FORMS_LINUX_SYSROOT': str(inputs.sysroot)}
    os.environ.update(values)
    os.environ['GUI_FORMS_LLVM_RUNTIME'] = str(inputs.runtime)
    result: list[str] = ['-DCMAKE_TOOLCHAIN_FILE=' + (source / 'cmake/llvm-linux.cmake').as_posix()]
    result.extend(f'-D{name}={value}' for name, value in values.items())
    return result


def prepare_macos(target: str, runtime: Path, inputs: Inputs) -> list[str]:
    result: list[str] = ['-DCMAKE_TOOLCHAIN_FILE=' + (inputs.stxlib / 'cmake/macos-from-linux.cmake').as_posix(),
                         '-DSTXMAC_ARCH=' + MACOS_TARGETS[target],
                         '-DSTXMAC_RUNTIMES_PREFIX=' + runtime.as_posix(),
                         '-DSTXMAC_LLVM_BIN=' + inputs.llvm_bin.as_posix()]
    return result


def prepare_windows(target: str, source: Path, work: Path, runtime: Path, inputs: Inputs) -> list[str]:
    arch: str = WINDOWS_TARGETS[target]
    toolchain: Path = own_runtime.cross_toolchain(work / 'windows-toolchain.cmake',
                                                  source / 'cmake/llvm-windows-msvc.cmake', '_gf', arch=arch)
    values: dict[str, str] = cross_runtime.windows_settings(runtime, inputs.stxlib, arch)
    os.environ.update(values)
    result: list[str] = ['-DCMAKE_TOOLCHAIN_FILE=' + toolchain.as_posix(), '-DGUI_FORMS_MSVC_RUNTIME=OWN',
                         '-DCMAKE_STRIP=' + (inputs.llvm_bin / 'llvm-strip').as_posix()]
    result.extend(f'-D{name}={value}' for name, value in values.items())
    return result


def prepare(target: str, source: Path, work: Path, inputs: Inputs, jobs: int) -> list[str]:
    """Set the environment of target's route, build its runtime under work unless one is given, and return its
    configure options."""
    os.environ['GUI_FORMS_HOST_TOOLS_DIR'] = str(inputs.host_tools)
    cross_runtime.set_environment(target, source, inputs.stxlib, work, inputs.llvm_bin)
    options: list[str]
    if target in LINUX_TARGETS:
        options = prepare_linux(target, source, inputs)
    else:
        runtime: Path | None = inputs.target_runtime
        if runtime is None:
            runtime = cross_runtime.build(target, inputs.stxlib, work, inputs.llvm_bin, jobs)
        options = (prepare_macos(target, runtime, inputs) if target in MACOS_TARGETS
                   else prepare_windows(target, source, work, runtime, inputs))
    options.extend(['-DGUI_FORMS_HOST_TOOLS_DIR=' + inputs.host_tools.as_posix(),
                    '-DFETCHCONTENT_SOURCE_DIR_STXLIB=' + inputs.stxlib.as_posix()])
    return options


def tools_toolchain(target: str, source: Path, work: Path, inputs: Inputs) -> list[str]:
    """The toolchain options of --part tools: the host's native ones or, on Linux with a sysroot, the sysroot's.

    A Linux host without the desktop's development packages still builds its
    tools from the sysroot. They run on that host, so the build is declared
    native (CMake keeps a CMAKE_CROSSCOMPILING a toolchain file sets), and it
    runs the generators it compiles instead of asking for host tools."""
    if target not in LINUX_TARGETS or inputs.sysroot is None:
        return toolkit_configure.toolchain_options(source)
    options: list[str] = prepare_linux(target, source, inputs)
    wrapper: Path = work / 'native-from-sysroot.cmake'
    wrapper.write_text('set(CMAKE_CROSSCOMPILING FALSE)\n'
                       f'include("{(source / "cmake/llvm-linux.cmake").as_posix()}")\n', encoding='utf-8')
    options[0] = '-DCMAKE_TOOLCHAIN_FILE=' + wrapper.as_posix()
    return options


def recorded_tools(tree: Path) -> dict[str, Path]:
    """The tools a native build recorded in gui_forms_host_tools.cmake, by file name."""
    text: str = (tree / 'gui_forms_host_tools.cmake').read_text(encoding='utf-8')
    result: dict[str, Path] = {}
    match: re.Match[str]
    for match in re.finditer(r'^set\(GUI_FORMS_HOST_TOOL_(\w+) \[==\[(.+)\]==\]\)$', text, re.MULTILINE):
        result[match.group(1)] = Path(match.group(2))
    return result


def build_tools(target: str, source: Path, prefix: Path, work: Path, inputs: Inputs, jobs: int) -> None:
    """Build this host's build-time tools and copy them into prefix/bin."""
    work.mkdir(parents=True, exist_ok=True)
    if inputs.llvm_bin is not None:
        os.environ['PATH'] = str(inputs.llvm_bin) + os.pathsep + os.environ['PATH']
    if inputs.runtime is not None:
        os.environ['GUI_FORMS_LLVM_RUNTIME'] = str(inputs.runtime)
    # The tools a build makes are never taken from another build.
    os.environ.pop('GUI_FORMS_HOST_TOOLS_DIR', None)
    toolkit: Path = work / 'gui-forms'
    host: str = target.split('-', 1)[0]
    options: list[str] = [*toolkit_configure.toolkit_options(source, prefix, False,
                                                             tools_toolchain(target, source, work, inputs)),
                          *toolkit_configure.host_options(host), '-DGUI_FORMS_LOCALIZABLE_PLUGIN=OFF',
                          '-DGUI_FORMS_EFFECT_VERIFY=OFF']
    if inputs.stxlib is not None:
        options.append('-DFETCHCONTENT_SOURCE_DIR_STXLIB=' + inputs.stxlib.as_posix())
    toolkit_configure.configure_kept(toolkit, 'cmake', '-S', source, '-B', toolkit, '-G', 'Ninja', *options)
    toolkit_configure.run('cmake', '--build', toolkit, '--parallel', jobs, '--target', *TOOL_TARGETS)
    suffix: str = '.exe' if host == 'windows' else ''
    programs: dict[str, Path] = recorded_tools(toolkit)
    name: str
    for name in STX_TOOLS:
        programs[name] = toolkit / 'stx-package/stx/bin' / (name + suffix)
    destination: Path = prefix / 'bin'
    destination.mkdir(parents=True, exist_ok=True)
    for name in (*TOOL_TARGETS, *STX_TOOLS):
        program: Path | None = programs.get(name)
        if program is None or not program.is_file():
            raise RuntimeError(f'the tools build made no {name}')
        shutil.copy2(program, destination / (name + suffix))
    print(f'GUI.Forms build-time tools for {target} installed in {prefix}', flush=True)


def generated_outputs(tree: Path, listing: str) -> dict[str, str]:
    """The SHA-256 of each generated file of a build tree, by its path in the tree.

    listing is `ninja -t targets all`: a custom command's outputs that are
    regular files of the tree and neither program nor library, so the
    headers, icons, font packs and tables this host's tools wrote."""
    result: dict[str, str] = {}
    root: Path = tree.resolve()
    line: str
    for line in listing.splitlines():
        name: str
        rule: str
        name, _, rule = line.rpartition(': ')
        if rule != 'CUSTOM_COMMAND' or name.endswith(NOT_GENERATED):
            continue
        path: Path = (tree / name).resolve()
        if not path.is_file() or not path.is_relative_to(root):
            continue
        relative: Path = path.relative_to(root)
        if 'CMakeFiles' in relative.parts:
            continue
        result[relative.as_posix()] = hashlib.sha256(path.read_bytes()).hexdigest()
    return dict(sorted(result.items()))


def write_generated(tree: Path, output: Path) -> None:
    """Record what the host's tools wrote in this build, so two building hosts can be compared by it."""
    listing: str = subprocess.run(['ninja', '-C', str(tree), '-t', 'targets', 'all'], check=True, capture_output=True,
                                  text=True).stdout
    record: dict[str, object] = {'schema': GENERATED_SCHEMA, 'files': generated_outputs(tree, listing)}
    output.write_text(json.dumps(record, indent=2, sort_keys=True) + '\n', encoding='utf-8')
