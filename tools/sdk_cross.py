"""The cross half of tools/build_sdk.py: which toolchain file builds a target on
any host, what each needs, and the build-time tools a cross build runs.

One route a target, the same on every building host, so two hosts with the
same inputs write the same bytes:

  linux-x64, linux-arm64      cmake/llvm-linux.cmake over a sysroot and the
                              target's static runtime (template_harness's
                              linux_sysroot.py and build_linux_runtimes.py)
  macos-arm64                 STXlib's cmake/macos-from-linux.cmake over its
                              generated macOS declarations, with the runtime
                              its tools/macos_runtimes builds here
  windows-x64, windows-arm64  cmake/llvm-windows-msvc.cmake with STXlib's own
                              runtime, which tools/own_runtime.py builds here

No route reads the building machine's own libraries, headers or SDK. Like
build_sdk.py this imports nothing from template_harness.
"""
from __future__ import annotations

import argparse
from dataclasses import dataclass
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

import own_runtime
import toolkit_configure

LINUX_TARGETS: dict[str, str] = {'linux-x64': 'x64', 'linux-arm64': 'arm64'}
MACOS_TARGETS: dict[str, str] = {'macos-arm64': 'arm64'}
WINDOWS_TARGETS: dict[str, str] = {'windows-x64': 'x64', 'windows-arm64': 'arm64'}
MACOS_MINIMUM: str = '14.0'
# What STXlib's macOS runtimes compile beside libc++'s own parts.
MACOS_SOURCE_PARTS: tuple[str, ...] = own_runtime.LLVM_SOURCE_PARTS + ('libunwind/', 'compiler-rt/')
# Apple's tool names, which CMake's bundle steps and
# cmake/CheckSystemImports.cmake call, and LLVM's programs for them.
APPLE_TOOLS: dict[str, str] = {'otool': 'llvm-objdump', 'install_name_tool': 'llvm-objcopy', 'strip': 'llvm-strip',
                               'nm': 'llvm-nm', 'ar': 'llvm-ar', 'ranlib': 'llvm-ranlib'}
# The programs a cross build runs (cmake/HostTools.cmake) and this
# repository's targets for them; the stx package brings the other two.
TOOL_TARGETS: tuple[str, ...] = ('gui_forms_stock_icon_generator', 'gui_forms_form_compiler',
                                 'gui_forms_form_compiler_lab', 'gui_forms_theme_check', 'gui_forms_icon_tool',
                                 'gui_forms_helpbook_compiler')
STX_TOOLS: tuple[str, ...] = ('stx_fontpack_tool', 'stx_svg_pack')
RUNTIME_NAME: str = 'runtime'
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


def add_arguments(parser: argparse.ArgumentParser) -> None:
    group: argparse._ArgumentGroup = parser.add_argument_group('cross builds (sdk_cross.py)')
    group.add_argument('--llvm-bin', default=os.environ.get('LLVM_BIN', ''),
                       help="the pinned LLVM's bin directory (default: $LLVM_BIN, else clang's on PATH)")
    group.add_argument('--host-tools', default=os.environ.get('GUI_FORMS_HOST_TOOLS_DIR', ''),
                       help='the prefix --part tools installed into (default: $GUI_FORMS_HOST_TOOLS_DIR)')
    group.add_argument('--stxlib', default=os.environ.get('STXLIB_SOURCE', ''),
                       help='an STXlib checkout at the commit stx pins (default: $STXLIB_SOURCE)')
    group.add_argument('--sysroot', default=os.environ.get('GUI_FORMS_LINUX_SYSROOT', ''),
                       help="a Linux target's sysroot (default: $GUI_FORMS_LINUX_SYSROOT)")
    group.add_argument('--runtime', default=os.environ.get('GUI_FORMS_LLVM_RUNTIME', ''),
                       help="a Linux target's static C++ runtime, or for --part tools the host's "
                            '(default: $GUI_FORMS_LLVM_RUNTIME)')


def given_path(value: str) -> Path | None:
    result: Path | None = Path(value).resolve() if value else None
    return result


def inputs_of(arguments: argparse.Namespace) -> Inputs:
    llvm_bin: Path | None = given_path(arguments.llvm_bin)
    if llvm_bin is None:
        clang: str | None = shutil.which('clang')
        llvm_bin = Path(clang).resolve().parent if clang is not None else None
    result: Inputs = Inputs(llvm_bin, given_path(arguments.host_tools), given_path(arguments.stxlib),
                            given_path(arguments.sysroot), given_path(arguments.runtime))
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
    if inputs.host_tools is None or not inputs.host_tools.is_dir():
        missing.append('--host-tools (a prefix build_sdk.py --part tools made on this host)')
    if inputs.stxlib is None or not (inputs.stxlib / 'cmake').is_dir():
        missing.append('--stxlib (an STXlib checkout at the commit stx pins)')
    if target in LINUX_TARGETS:
        if inputs.sysroot is None or not (inputs.sysroot / 'usr/include').is_dir():
            missing.append(f"--sysroot (a {target} sysroot, template_harness harness/linux_sysroot.py)")
        if inputs.runtime is None or not (inputs.runtime / 'include/c++/v1').is_dir():
            missing.append(f"--runtime (the {target} runtime, template_harness harness/build_linux_runtimes.py)")
    if missing:
        raise ValueError(f'{target} is a cross build and needs ' + '; '.join(missing))


def set_path_maps(source: Path, stxlib: Path, work: Path) -> None:
    """Map this machine's folders out of __FILE__ and debug paths, as
    tools/cross_path_maps.sh does: through the environment, which every first
    configure reads, the stx package's and the runtimes' included. clang
    applies the last map that matches, so work, which may lie in the
    checkout, comes after it, and the LLVM source, which lies in work, last."""
    maps: str = ' '.join(f'-ffile-prefix-map={folder.as_posix()}={name}'
                         for folder, name in ((source, 'gui_forms'), (stxlib, 'stxlib'), (work, 'build'),
                                              (work / 'llvm', 'llvm')))
    variable: str
    for variable in ('CFLAGS', 'CXXFLAGS', 'OBJCFLAGS', 'OBJCXXFLAGS'):
        os.environ[variable] = maps


def prepare_linux(target: str, source: Path, inputs: Inputs) -> list[str]:
    values: dict[str, str] = {'GUI_FORMS_LINUX_TARGET': LINUX_TARGETS[target],
                              'GUI_FORMS_LINUX_SYSROOT': str(inputs.sysroot)}
    os.environ.update(values)
    os.environ['GUI_FORMS_LLVM_RUNTIME'] = str(inputs.runtime)
    result: list[str] = ['-DCMAKE_TOOLCHAIN_FILE=' + (source / 'cmake/llvm-linux.cmake').as_posix()]
    result.extend(f'-D{name}={value}' for name, value in values.items())
    return result


def write_macos_runtime_manifest(runtime: Path) -> None:
    """runtime-manifest.json, by which a macOS packager knows the runtime a program carries."""
    record: dict[str, str] = {'llvm_version': own_runtime.LLVM_VERSION, 'deployment_target': MACOS_MINIMUM,
                              'source_sha256': own_runtime.LLVM_SOURCE_SHA256,
                              'recipe': 'STXlib tools/macos_runtimes/build_runtimes.sh'}
    (runtime / 'runtime-manifest.json').write_text(json.dumps(record, indent=2, sort_keys=True) + '\n',
                                                   encoding='utf-8')


def place_apple_tools(tools: Path, llvm_bin: Path) -> None:
    """Fill tools with LLVM's programs under Apple's names: links, or copies where links are not permitted."""
    tools.mkdir(parents=True, exist_ok=True)
    suffix: str = '.exe' if os.name == 'nt' else ''
    name: str
    program: str
    for name, program in APPLE_TOOLS.items():
        link: Path = tools / (name + suffix)
        link.unlink(missing_ok=True)
        try:
            link.symlink_to(llvm_bin / (program + suffix))
        except OSError:
            shutil.copy2(llvm_bin / (program + suffix), link)


def prepare_macos(target: str, work: Path, inputs: Inputs, jobs: int) -> list[str]:
    tools: Path = work / 'apple-tools'
    place_apple_tools(tools, inputs.llvm_bin)
    os.environ['PATH'] = str(tools) + os.pathsep + os.environ['PATH']
    os.environ['STXMAC_LLVM_BIN'] = str(inputs.llvm_bin)
    runtime: Path = work / RUNTIME_NAME
    archives: Path = work / 'llvm'
    archives.mkdir(parents=True, exist_ok=True)
    llvm_source: Path = own_runtime.fetch_llvm_source(archives, MACOS_SOURCE_PARTS)
    environment: dict[str, str] = dict(os.environ, LLVM_SRC=str(llvm_source), BUILD_DIR=str(work / 'runtime-tree'),
                                       PREFIX=str(runtime), JOBS=str(jobs), STXMAC_ARCH=MACOS_TARGETS[target])
    own_runtime.run('sh', inputs.stxlib / 'tools/macos_runtimes/build_runtimes.sh', environment=environment)
    write_macos_runtime_manifest(runtime)
    result: list[str] = ['-DCMAKE_TOOLCHAIN_FILE=' + (inputs.stxlib / 'cmake/macos-from-linux.cmake').as_posix(),
                         '-DSTXMAC_ARCH=' + MACOS_TARGETS[target],
                         '-DSTXMAC_RUNTIMES_PREFIX=' + runtime.as_posix(),
                         '-DSTXMAC_LLVM_BIN=' + inputs.llvm_bin.as_posix()]
    return result


def prepare_windows(target: str, source: Path, work: Path, inputs: Inputs, jobs: int) -> list[str]:
    arch: str = WINDOWS_TARGETS[target]
    runtime: Path = work / RUNTIME_NAME
    own_runtime.run(sys.executable, '-B', source / 'tools/own_runtime.py', 'build', '--out', runtime, '--arch', arch,
                    '--jobs', str(jobs))
    toolchain: Path = own_runtime.cross_toolchain(work / 'windows-toolchain.cmake',
                                                  source / 'cmake/llvm-windows-msvc.cmake', '_gf', arch=arch)
    values: dict[str, str] = own_runtime.settings(runtime, arch)
    os.environ.update(values)
    result: list[str] = ['-DCMAKE_TOOLCHAIN_FILE=' + toolchain.as_posix(), '-DGUI_FORMS_MSVC_RUNTIME=OWN',
                         '-DCMAKE_STRIP=' + (inputs.llvm_bin / 'llvm-strip').as_posix()]
    result.extend(f'-D{name}={value}' for name, value in values.items())
    return result


def prepare(target: str, source: Path, work: Path, inputs: Inputs, jobs: int) -> list[str]:
    """Build what target's route needs under work and return its configure options."""
    os.environ['PATH'] = str(inputs.llvm_bin) + os.pathsep + os.environ['PATH']
    os.environ['GUI_FORMS_HOST_TOOLS_DIR'] = str(inputs.host_tools)
    set_path_maps(source, inputs.stxlib, work)
    options: list[str]
    if target in LINUX_TARGETS:
        options = prepare_linux(target, source, inputs)
    elif target in MACOS_TARGETS:
        options = prepare_macos(target, work, inputs, jobs)
    else:
        options = prepare_windows(target, source, work, inputs, jobs)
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
    toolkit_configure.run('cmake', '-S', source, '-B', toolkit, '-G', 'Ninja', *options)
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
