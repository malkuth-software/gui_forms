#!/usr/bin/env python3
"""macOS from the Linux build host: the NUC builds, a hosted Mac runs what it built.

Owner ruling (2026-12-23, option 1): in CI the NUC builds every macOS target and GitHub's
hosted macOS machines only run what the NUC built; what ships (the SDK, the caches applications
inherit, the runtime asset) is the NUC's, linked against the runtimes STXlib builds from its
generated macOS declarations (the Go method, CrossCompileOSX policy amendment 4: no Apple
header, stub, module data or library is read on the NUC).

  macos_cross.py key [--github-output]
      the runtimes' cache key: the STXlib commit stx pins, the gf1 ld64.lld's SHA-256 and clang's
      version.
  macos_cross.py prepare --runtimes DIR [--jobs N] [--github-env]
      on the build host: STXlib at the commit stx pins (in .ci/macos-cross/stxlib), the pinned
      gf1 ld64.lld for linux-x64 (template_harness harness/pinned_lld.py --host linux-x64, which
      fails while it is unpublished: nothing links with a stock ld64.lld), the toolchain's
      directory of programs (the pinned clang's and that linker), and, unless DIR already holds
      them for the same key, STXlib's runtimes (libc++, libc++abi, libunwind, the builtins and
      the asan, ubsan and tsan dylibs) from LLVM's sha256-pinned source, by template_harness's
      harness/build_declared_macos_runtimes.py. Then the fixed root (link). --github-env writes
      GUI_FORMS_MACOS_TARGET, STXLIB_SOURCE, STXMAC_RUNTIMES_PREFIX, STXMAC_LLVM_BIN and
      GUI_FORMS_LLVM_RUNTIME (the same payload: the runtime the caches carry) for the job's later steps.
  macos_cross.py host-tools (--archive FILE | --build) [--jobs N] [--github-env]
      the Linux x64 build-time tools the cross build runs (cmake/HostTools.cmake): unpacked from a
      linux-x64 test cache (--archive, native-linux-x64's), or built here (--build: a native
      configure of this commit with cmake/llvm.cmake and the Linux runtime GUI_FORMS_LLVM_RUNTIME
      names, before prepare points it at the macOS payload). --github-env writes
      GUI_FORMS_HOST_TOOLS_DIR, the folders holding them.
  macos_cross.py link
      the fixed root, on both machines: /tmp/macos-nuc/src is a link to the workspace (the folder
      holding gui_forms/ and template_harness/), and /tmp/macos-nuc/python3 one to this Python.
      Every tree of a cross build is configured through the root, so the paths CMake, CTest and
      the job record (tools/ci_build.py) are the same on the Mac, whose checkout of the same
      commit the root names there.
  macos_cross.py pack --out FILE [--list FILE] [PATH...]
      the paths the Mac runs (relative to the workspace; --list reads them from the pack.txt
      tools/ci_build.py --testhost-job wrote), without objects or static archives.
  macos_cross.py run --job FILE
      on the Mac: link, then each step of the job ci_build.py recorded, in order; the first failure
      stops the run. It compiles nothing: a step that named a compiler would fail, as CC and CXX
      name /usr/bin/false in the run job.

Standard library only; Python 3.11 or later.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile

HERE: Path = Path(__file__).resolve().parent
SOURCE: Path = HERE.parent
WORKSPACE: Path = SOURCE.parent
sys.path.insert(0, str(HERE))
import own_runtime  # noqa: E402

FIXED: Path = Path('/tmp/macos-nuc')
ROOT_LINK: Path = FIXED / 'src'
PYTHON_LINK: Path = FIXED / 'python3'
ARCH: str = 'arm64'
LLD_HOST: str = 'linux-x64'
RECIPE_VERSION: str = '1'
STAMP: str = 'macos-cross-stamp.json'
PROGRAMS: tuple[str, ...] = ('clang', 'clang++', 'llvm-ar', 'llvm-ranlib', 'llvm-nm', 'llvm-objdump', 'llvm-objcopy',
                             'llvm-strip', 'llvm-cxxfilt')
REQUIRED: tuple[str, ...] = ('include/c++/v1/__config_site', 'lib/libc++.a', 'lib/libc++abi.a', 'lib/libunwind.a',
                             'lib/libclang_rt.osx.a', 'lib/darwin/libclang_rt.asan_osx_dynamic.dylib',
                             'lib/darwin/libclang_rt.ubsan_osx_dynamic.dylib',
                             'lib/darwin/libclang_rt.tsan_osx_dynamic.dylib')
# Objects and archives stay on the NUC: the Mac runs programs, scripts and CTest.
PACK_EXCLUDED_SUFFIXES: tuple[str, ...] = ('.o', '.a', '.obj', '.ninja_log', '.ninja_deps')


def say(text: str) -> None:
    print('macos_cross: ' + text, flush=True)


def file_sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open('rb') as stream:
        for block in iter(lambda: stream.read(1 << 20), b''):
            digest.update(block)
    return digest.hexdigest()


def pinned_lld() -> Path:
    """The gf1 ld64.lld for this host; pinned_lld.py fails (and so does this) while it is unpublished."""
    script: Path = WORKSPACE / 'template_harness/harness/pinned_lld.py'
    output: str = subprocess.run([sys.executable, '-B', str(script), 'path', '--host', LLD_HOST], check=True,
                                 capture_output=True, text=True).stdout.strip()
    program: Path = Path(output)
    version: str = subprocess.run([str(program), '--version'], check=True, capture_output=True, text=True).stdout
    if 'gf1 LLD 23.1.7' not in version:
        raise SystemExit(f'macos_cross: {program} reports {version.strip()!r}, not the gf1 ld64.lld')
    return program


def clang_directory() -> Path:
    clang: str | None = shutil.which('clang')
    if clang is None:
        raise SystemExit('macos_cross: no clang on PATH (the pinned LLVM 23.1.7: linux_llvm.py install)')
    return Path(clang).resolve().parent


def key_of(stxlib_commit: str, lld: Path) -> str:
    clang: Path = clang_directory() / 'clang'
    version: str = subprocess.run([str(clang), '--version'], check=True, capture_output=True, text=True).stdout
    stamp: dict[str, str] = {'recipe': RECIPE_VERSION, 'arch': ARCH, 'stxlib': stxlib_commit,
                             'lld': file_sha256(lld), 'clang': version.splitlines()[0],
                             'llvm_source': own_runtime.LLVM_SOURCE_SHA256}
    return hashlib.sha256(json.dumps(stamp, sort_keys=True).encode('utf-8')).hexdigest()[:24]


def link() -> None:
    FIXED.mkdir(parents=True, exist_ok=True)
    for path, target in ((ROOT_LINK, WORKSPACE), (PYTHON_LINK, Path(sys.executable))):
        if path.is_symlink() or path.exists():
            path.unlink()
        path.symlink_to(target)
    say(f'{ROOT_LINK} -> {WORKSPACE}, {PYTHON_LINK} -> {sys.executable}')


def program_directory(lld: Path, destination: Path) -> Path:
    """STXMAC_LLVM_BIN: the pinned clang's programs and the gf1 ld64.lld, which the toolchain file
    searches before clang's own directory."""
    llvm: Path = clang_directory()
    if destination.exists():
        shutil.rmtree(destination)
    destination.mkdir(parents=True)
    for name in PROGRAMS:
        if not (llvm / name).exists():
            raise SystemExit(f'macos_cross: no {name} in {llvm}')
        (destination / name).symlink_to(llvm / name)
    (destination / 'ld64.lld').symlink_to(lld)
    return destination


def command_key(arguments: argparse.Namespace) -> None:
    _, commit = own_runtime.stxlib_pin()
    key: str = key_of(commit, pinned_lld())
    say(f'runtimes key: STXlib {commit[:7]}: {key}')
    output: str = os.environ.get('GITHUB_OUTPUT', '')
    if arguments.github_output and output:
        with open(output, 'a', encoding='utf-8') as stream:
            stream.write(f'key={key}\n')


def command_prepare(arguments: argparse.Namespace) -> None:
    work: Path = WORKSPACE / '.ci/macos-cross'
    work.mkdir(parents=True, exist_ok=True)
    repository, commit = own_runtime.stxlib_pin()
    stxlib: Path = work / 'stxlib'
    own_runtime.fetch_stxlib(repository, commit, stxlib)
    lld: Path = pinned_lld()
    programs: Path = program_directory(lld, work / 'bin')
    runtimes: Path = arguments.runtimes.resolve()
    key: str = key_of(commit, lld)
    stamp: Path = runtimes / STAMP
    current: bool = (stamp.is_file() and json.loads(stamp.read_text(encoding='utf-8')).get('key') == key
                     and all((runtimes / name).is_file() for name in REQUIRED))
    if current:
        say(f'runtimes {runtimes} are current ({key})')
    else:
        # template_harness's builder: STXlib's recipe, the notices, the stamp and the manifest
        # (harness/build_declared_macos_runtimes.py), the one recipe runtime-release.yml publishes.
        own_runtime.run(sys.executable, '-B', WORKSPACE / 'template_harness/harness/build_declared_macos_runtimes.py',
                        '--stxlib', stxlib, '--prefix', runtimes, '--work', work / 'runtimes',
                        '--llvm-bin', programs, '--key', key, '--jobs', str(arguments.jobs))
    link()
    settings: dict[str, str] = {'GUI_FORMS_MACOS_TARGET': ARCH, 'STXLIB_SOURCE': str(stxlib),
                                'STXMAC_RUNTIMES_PREFIX': str(runtimes), 'STXMAC_LLVM_BIN': str(programs),
                                # cmake/llvm.cmake's runtime variable names the payload the caches carry.
                                'GUI_FORMS_LLVM_RUNTIME': str(runtimes)}
    for name, value in settings.items():
        say(f'{name}={value}')
    environment_file: str = os.environ.get('GITHUB_ENV', '')
    if arguments.github_env and environment_file:
        with open(environment_file, 'a', encoding='utf-8') as stream:
            for name, value in settings.items():
                stream.write(f'{name}={value}\n')


# The build-time tools (cmake/HostTools.cmake): their host file names, and the targets that build them.
HOST_TOOLS: tuple[str, ...] = ('gui_forms_stock_icon_generator', 'stx_fontpack_tool', 'gui_forms_form_compiler',
                               'gui_forms_form_compiler_lab', 'gui_forms_theme_check', 'gui_forms_icon_tool',
                               'gui_forms_helpbook_compiler', 'gui_forms_lamp_keys')
HOST_TOOL_TARGETS: tuple[str, ...] = ('gui_forms_stock_icon_generator', 'gui_forms_form_compiler',
                                      'gui_forms_form_compiler_lab', 'gui_forms_theme_check', 'gui_forms_icon_tool',
                                      'gui_forms_helpbook_compiler')


def command_host_tools(arguments: argparse.Namespace) -> None:
    work: Path = WORKSPACE / '.ci/macos-cross'
    root: Path
    if arguments.archive is not None:
        root = work / 'host-tools'
        if root.exists():
            shutil.rmtree(root)
        root.mkdir(parents=True)
        with tarfile.open(arguments.archive) as archive:
            archive.extractall(root, filter='data')
    else:
        if os.environ.get('GUI_FORMS_MACOS_TARGET'):
            raise SystemExit('macos_cross host-tools --build is a native build: run it before prepare')
        root = work / 'host'
        own_runtime.run('cmake', '-S', SOURCE, '-B', root, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
                        '-DCMAKE_TOOLCHAIN_FILE=' + str(SOURCE / 'cmake/llvm.cmake'),
                        '-DGUI_FORMS_STX_PACKAGE_DIR=' + str(work / 'host-stx-package'),
                        '-DGUI_FORMS_LOCALIZABLE_PLUGIN=OFF', '-DGUI_FORMS_BUILD_GALLERY_MODEL=OFF')
        own_runtime.run('cmake', '--build', root, '--parallel', str(arguments.jobs), '--target', *HOST_TOOL_TARGETS)
    folders: list[str] = sorted({str(path.parent.resolve()) for path in root.rglob('*')
                                 if path.name in HOST_TOOLS and path.is_file()})
    if not folders:
        raise SystemExit(f'macos_cross host-tools: {root} holds none of the build-time tools')
    value: str = ';'.join(folders)
    say(f'GUI_FORMS_HOST_TOOLS_DIR={value}')
    environment_file: str = os.environ.get('GITHUB_ENV', '')
    if arguments.github_env and environment_file:
        with open(environment_file, 'a', encoding='utf-8') as stream:
            stream.write(f'GUI_FORMS_HOST_TOOLS_DIR={value}\n')


def command_pack(arguments: argparse.Namespace) -> None:
    out: Path = arguments.out.resolve()
    out.parent.mkdir(parents=True, exist_ok=True)

    def keep(info: tarfile.TarInfo) -> tarfile.TarInfo | None:
        name: str = info.name
        if info.isfile() and name.endswith(PACK_EXCLUDED_SUFFIXES):
            return None
        if '/stxmac/requests/' in name:
            return None
        return info

    trees: list[str] = list(arguments.trees)
    if arguments.list is not None:
        trees.extend(line for line in arguments.list.read_text(encoding='utf-8').splitlines() if line)
    if not trees:
        raise SystemExit('macos_cross pack: nothing to pack')
    with tarfile.open(out, 'w') as archive:
        for tree in trees:
            path: Path = WORKSPACE / tree
            if not path.exists():
                raise SystemExit(f'macos_cross pack: no {path}')
            archive.add(path, arcname=tree, filter=keep)
    say(f'{out}: {out.stat().st_size >> 20} MB')


def command_run(arguments: argparse.Namespace) -> None:
    link()
    job: dict[str, object] = json.loads(arguments.job.read_text(encoding='utf-8'))
    steps: list[dict[str, object]] = job['steps']  # type: ignore[assignment]
    say(f'{len(steps)} steps from {arguments.job}')
    for index, step in enumerate(steps, 1):
        argv: list[str] = [str(part) for part in step['argv']]  # type: ignore[union-attr]
        environment: dict[str, str] = dict(os.environ)
        environment.update({str(name): str(value) for name, value in dict(step.get('env', {})).items()})
        print(f'== {index}/{len(steps)} {step.get("name", "")}: ' + ' '.join(argv), flush=True)
        completed = subprocess.run(argv, cwd=str(step.get('cwd') or ROOT_LINK), env=environment)
        if completed.returncode != 0:
            raise SystemExit(f'macos_cross run: step {index} ({step.get("name", "")}) exited {completed.returncode}')
    say('every step passed')


def main() -> None:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    commands = parser.add_subparsers(dest='command', required=True)
    key = commands.add_parser('key')
    key.add_argument('--github-output', action='store_true')
    prepare = commands.add_parser('prepare')
    prepare.add_argument('--runtimes', type=Path, required=True)
    prepare.add_argument('--jobs', type=int, default=4)
    prepare.add_argument('--github-env', action='store_true')
    host_tools = commands.add_parser('host-tools')
    source = host_tools.add_mutually_exclusive_group(required=True)
    source.add_argument('--archive', type=Path)
    source.add_argument('--build', action='store_true')
    host_tools.add_argument('--jobs', type=int, default=4)
    host_tools.add_argument('--github-env', action='store_true')
    commands.add_parser('link')
    pack = commands.add_parser('pack')
    pack.add_argument('--out', type=Path, required=True)
    pack.add_argument('--list', type=Path, default=None)
    pack.add_argument('trees', nargs='*')
    run = commands.add_parser('run')
    run.add_argument('--job', type=Path, required=True)
    arguments: argparse.Namespace = parser.parse_args()
    if arguments.command == 'key':
        command_key(arguments)
    elif arguments.command == 'prepare':
        command_prepare(arguments)
    elif arguments.command == 'host-tools':
        command_host_tools(arguments)
    elif arguments.command == 'link':
        link()
    elif arguments.command == 'pack':
        command_pack(arguments)
    else:
        command_run(arguments)


if __name__ == '__main__':
    main()
