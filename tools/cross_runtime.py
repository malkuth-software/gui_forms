#!/usr/bin/env python3
"""Build the C++ runtime a macOS or Windows cross build links, once for every
GUI.Forms commit that leaves its inputs alone:

  python3 tools/cross_runtime.py --target <macos-arm64|windows-x64|windows-arm64> --llvm-bin <llvm>/bin \\
      --stxlib <stxlib> --prefix <dir> [--work <dir>] [--jobs N]

build_sdk.py --target-runtime <dir> then links it; without that option
sdk_cross.py runs the same steps in the SDK's own work directory.

  macos-arm64                 STXlib's tools/macos_runtimes: libc++, libc++abi,
                              libunwind and the compiler's builtins, over
                              STXlib's generated macOS declarations
  windows-x64, windows-arm64  tools/own_runtime.py's: static libc++ and
                              STXlib's own Windows runtime

What decides its bytes is LLVM's source (own_runtime.py pins it), the
compiler, and the files it reads of STXlib and of this repository. Of this
repository those are this file, own_runtime.py and, for Windows, the
cmake/llvm-windows-msvc*.cmake files: template_harness's tapeout.py builds it
in a checkout that holds nothing else, so a new input must be added there too
or the build does not find it.
"""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

import own_runtime

MACOS_TARGETS: dict[str, str] = {'macos-arm64': 'arm64'}
WINDOWS_TARGETS: dict[str, str] = {'windows-x64': 'x64', 'windows-arm64': 'arm64'}
MACOS_MINIMUM: str = '14.0'
# What STXlib's macOS runtimes compile beside libc++'s own parts.
MACOS_SOURCE_PARTS: tuple[str, ...] = own_runtime.LLVM_SOURCE_PARTS + ('libunwind/', 'compiler-rt/')
# Apple's tool names, which CMake's bundle steps and
# cmake/CheckSystemImports.cmake call, and LLVM's programs for them.
APPLE_TOOLS: dict[str, str] = {'otool': 'llvm-objdump', 'install_name_tool': 'llvm-objcopy', 'strip': 'llvm-strip',
                               'nm': 'llvm-nm', 'ar': 'llvm-ar', 'ranlib': 'llvm-ranlib'}
RUNTIME_NAME: str = 'runtime'
# The parts of a finished Windows runtime; the rest of its tree is the build's.
WINDOWS_PARTS: tuple[str, ...] = ('own-runtime/lib', 'libcxx')


def required_file(target: str) -> str:
    """The file by which a directory is known for target's runtime."""
    result: str = 'lib/libclang_rt.osx.a' if target in MACOS_TARGETS else 'own-runtime/lib/stxlib_libc.lib'
    return result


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


def set_environment(target: str, source: Path, stxlib: Path, work: Path, llvm_bin: Path) -> None:
    """What every step of a macOS or Windows cross build reads from the environment: the tools and the path maps."""
    folders: list[str] = [str(llvm_bin)]
    if target in MACOS_TARGETS:
        tools: Path = work / 'apple-tools'
        place_apple_tools(tools, llvm_bin)
        folders.insert(0, str(tools))
        os.environ['STXMAC_LLVM_BIN'] = str(llvm_bin)
    os.environ['PATH'] = os.pathsep.join([*folders, os.environ['PATH']])
    set_path_maps(source, stxlib, work)


def write_macos_runtime_manifest(runtime: Path) -> None:
    """runtime-manifest.json, by which a macOS packager knows the runtime a program carries."""
    record: dict[str, str] = {'llvm_version': own_runtime.LLVM_VERSION, 'deployment_target': MACOS_MINIMUM,
                              'source_sha256': own_runtime.LLVM_SOURCE_SHA256,
                              'recipe': 'STXlib tools/macos_runtimes/build_runtimes.sh'}
    (runtime / 'runtime-manifest.json').write_text(json.dumps(record, indent=2, sort_keys=True) + '\n',
                                                   encoding='utf-8')


def build(target: str, stxlib: Path, work: Path, llvm_bin: Path, jobs: int) -> Path:
    """Build target's runtime in work/runtime, in the environment set_environment made; that directory."""
    runtime: Path = work / RUNTIME_NAME
    archives: Path = work / 'llvm'
    archives.mkdir(parents=True, exist_ok=True)
    runtime.mkdir(parents=True, exist_ok=True)
    if target in MACOS_TARGETS:
        llvm_source: Path = own_runtime.fetch_llvm_source(archives, MACOS_SOURCE_PARTS)
        environment: dict[str, str] = dict(os.environ, LLVM_SRC=str(llvm_source), PREFIX=str(runtime), JOBS=str(jobs),
                                           BUILD_DIR=str(work / 'runtime-tree'), STXMAC_ARCH=MACOS_TARGETS[target])
        own_runtime.run('sh', stxlib / 'tools/macos_runtimes/build_runtimes.sh', environment=environment)
        write_macos_runtime_manifest(runtime)
    else:
        arch: str = WINDOWS_TARGETS[target]
        llvm_source = own_runtime.fetch_llvm_source(archives)
        libcxx: Path = own_runtime.build_libcxx(stxlib, llvm_source, runtime, jobs, arch)
        own_runtime.build_own_runtime(stxlib, libcxx, llvm_source, runtime, arch)
    if not (runtime / required_file(target)).is_file():
        raise RuntimeError(f'the runtime for {target} built without {required_file(target)}')
    return runtime


def windows_settings(runtime: Path, stxlib: Path, arch: str) -> dict[str, str]:
    """own_runtime.settings for a runtime whose STXlib is the build's own checkout."""
    result: dict[str, str] = dict(own_runtime.settings(runtime, arch), GUI_FORMS_OWN_RUNTIME_SOURCE=stxlib.as_posix())
    return result


def install(target: str, runtime: Path, prefix: Path) -> None:
    """Copy the finished runtime, without its build trees, into prefix."""
    prefix.mkdir(parents=True, exist_ok=True)
    if target in MACOS_TARGETS:
        shutil.copytree(runtime, prefix, symlinks=True, dirs_exist_ok=True)
        return
    part: str
    for part in WINDOWS_PARTS:
        shutil.copytree(runtime / part, prefix / part, symlinks=True, dirs_exist_ok=True)


def main(argv: list[str] | None = None) -> int:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(description=__doc__,
                                                              formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--target', required=True, choices=(*MACOS_TARGETS, *WINDOWS_TARGETS))
    parser.add_argument('--llvm-bin', type=Path, required=True, help="the pinned LLVM's bin directory")
    parser.add_argument('--stxlib', type=Path, required=True, help='an STXlib checkout at the commit stx pins')
    parser.add_argument('--prefix', type=Path, required=True, help='where the finished runtime goes')
    parser.add_argument('--work', type=Path, default=None,
                        help='the build directory (default: .build/runtime-<target> in this tree)')
    parser.add_argument('--jobs', type=int, default=os.cpu_count() or 4)
    arguments: argparse.Namespace = parser.parse_args(argv)
    target: str = arguments.target
    work: Path = (arguments.work or own_runtime.ROOT / '.build' / ('runtime-' + target)).resolve()
    llvm_bin: Path = arguments.llvm_bin.resolve()
    stxlib: Path = arguments.stxlib.resolve()
    if target in WINDOWS_TARGETS:
        # The toolchain file reads the Windows target from here.
        os.environ['GUI_FORMS_WINDOWS_ARCH'] = WINDOWS_TARGETS[target]
    try:
        set_environment(target, own_runtime.ROOT, stxlib, work, llvm_bin)
        install(target, build(target, stxlib, work, llvm_bin, arguments.jobs), arguments.prefix.resolve())
    except (RuntimeError, subprocess.CalledProcessError) as error:
        print(f'cross_runtime.py: {error}', file=sys.stderr)
        return 1
    print(f'C++ runtime for {target} installed in {arguments.prefix}', flush=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())
