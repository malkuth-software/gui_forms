#!/usr/bin/env python3
"""Build the Windows own runtime, and prove a build used nothing else.

GUI.Forms ships Windows on x86_64-pc-windows-msvc and, since the owner's
ruling of 2026-12-05 (the windows-arm64 study), aarch64-pc-windows-msvc,
with STXlib's runtime
(cmake/llvm-windows-msvc-own.cmake; owner, 2026-11-24: no MinGW, no
Visual C++ tools, no Windows SDK). Only the compiler binaries come from the
pinned LLVM 23.1.7 toolchain (CI: LLVM's own Windows release archive, which
template_harness harness/windows_toolchain.json pins); every header and library comes from what this tool builds:

  build     fetches STXlib at the commit stx pins (stx's stxlib.lock at the
            commit gui_forms' stx.lock names) and the LLVM 23.1.7 source
            (sha256-pinned), builds static libc++ with STXlib's
            tools/windows_libcxx/build_libcxx.sh, and builds STXlib's
            src/hosted/windows/own_runtime project (the startup objects,
            the C++ runtime, the C library with llvm-libc's portable core
            from the same LLVM source, the import libraries) with cmake/
            llvm-windows-msvc.cmake into <out>/own-runtime. A stamp of
            the inputs skips a build whose inputs match (CI restores <out>
            from a cache). --arch x64 or arm64 picks the target (default:
            GUI_FORMS_WINDOWS_ARCH, else HARNESS_WINDOWS_ARCH, else x64); the
            stamp records it, so one <out> holds one architecture. Prints
            the settings the toolchain reads; --github-env appends them to
            $GITHUB_ENV.
  key       prints the digest of the stamp a build would write (the
            STXlib commit stx pins, the LLVM source, the architecture and the
            recipe files; --arch as for build),
            as key=<digest> to $GITHUB_OUTPUT with --github-output: CI's
            cache key, so a move of stx that keeps its STXlib commit reuses
            the runtime instead of rebuilding it.
  evidence  for a configured and built tree: the compiler's #include
            search list (clang -v), which must hold libc++'s, clang's
            resource, STXlib's C library and Windows API directories and
            nothing else; the link commands, which must name STXlib's C
            library (stxlib_libc.lib) and libc++ and never ucrtbase.lib;
            every link map (GUI_FORMS_LINK_MAP), none naming a MinGW,
            Visual C++ or Windows SDK file; and the imports of every program
            and DLL in the tree and, with --dlls, under that folder, the C
            ABI DLL among them (ci_build.check_windows_sdk_imports' rule:
            Windows system DLLs and GUI.Forms' own DLLs only; never
            ucrtbase.dll, an api-ms-win-crt-* forwarder or any other C or
            C++ runtime DLL: TC-5, docs/integrity/STXC.md).

On a host other than Windows the build is a cross build (CMAKE_SYSTEM_NAME
Windows through wrapper toolchain files), for checking the target on a Mac.
The wrappers name clang and clang++ from PATH and lld-link as cache entries
(GUI_FORMS_LLD_LINK, else beside clang, else Homebrew's lld@23 keg, else
PATH), so the cross build needs nothing but llvm@23 on PATH.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import shlex
import shutil
import subprocess
import sys
import tarfile
import tomllib
import urllib.request

ROOT: Path = Path(__file__).resolve().parents[1]
LLVM_VERSION: str = '23.1.7'
LLVM_SOURCE_URL: str = (f'https://github.com/llvm/llvm-project/releases/download/llvmorg-{LLVM_VERSION}/'
                        f'llvm-project-{LLVM_VERSION}.src.tar.xz')
LLVM_SOURCE_SHA256: str = 'dad1251bcc0b96000c6dc68097b571b7de9794cb77c30c0adbd35d297de6923c'
# The parts of the LLVM source a runtimes build of libc++ reads; libc/ is also STXlib's C library's
# portable core (its src/hosted/windows/libc).
LLVM_SOURCE_PARTS: tuple[str, ...] = ('runtimes/', 'libcxx/', 'libcxxabi/', 'libc/', 'cmake/', 'llvm/cmake/',
                                      'llvm/utils/', 'third-party/')
# A machine that keeps the release archive names it here, and nothing is downloaded.
LLVM_SOURCE_VARIABLE: str = 'GUI_FORMS_LLVM_SOURCE_ARCHIVE'
# Files whose content decides the result, beside the two pins.
STAMP_INPUTS: tuple[str, ...] = ('cmake/llvm-windows-msvc.cmake', 'cmake/llvm-windows-msvc-own.cmake',
                                 'cmake/llvm-windows-msvc-rules.cmake', 'tools/own_runtime.py')
# The Windows targets (owner, 2026-12-05): architecture -> (triple, CMAKE_SYSTEM_PROCESSOR).
ARCHES: dict[str, tuple[str, str]] = {'x64': ('x86_64-pc-windows-msvc', 'AMD64'),
                                      'arm64': ('aarch64-pc-windows-msvc', 'ARM64')}
# Folder names a header or library of a build may never come from: MinGW-w64 and MSYS2 trees (Git for
# Windows' mingw64 among them), the Windows SDK and Visual C++.
FORBIDDEN_FOLDERS: re.Pattern[str] = re.compile(
    r'mingw|msys64|clang64|windows kits|microsoft visual studio|vc[/\\]tools[/\\]msvc', re.IGNORECASE)


def run(*command: str | Path, cwd: Path | None = None, environment: dict[str, str] | None = None) -> None:
    print('+ ' + ' '.join(str(part) for part in command), flush=True)
    subprocess.run([str(part) for part in command], check=True, cwd=cwd, env=environment)


def stxlib_pin() -> tuple[str, str]:
    """The STXlib repository and commit stx pins at gui_forms' stx.lock commit."""
    stx: dict[str, str] = tomllib.loads((ROOT / 'stx.lock').read_text(encoding='utf-8'))['stx']
    local = os.environ.get('GUI_FORMS_LOCAL_STX')
    if local:
        # A lockstep build may precede publication of both commits. Read the
        # lock from the pinned Git object, independent of local modifications.
        data = subprocess.check_output(['git', '-C', local, 'show', stx['commit'] + ':stxlib.lock'])
        pinned = tomllib.loads(data.decode('utf-8'))['stxlib']
        return pinned['repository'], pinned['commit']
    url: str = f'https://raw.githubusercontent.com/{stx["repository"]}/{stx["commit"]}/stxlib.lock'
    with urllib.request.urlopen(url, timeout=60) as response:
        lock: dict[str, str] = tomllib.loads(response.read().decode('utf-8'))['stxlib']
    return lock['repository'], lock['commit']


def default_arch() -> str:
    """The architecture a build names when --arch is not given: GUI_FORMS_WINDOWS_ARCH, else
    HARNESS_WINDOWS_ARCH (CI sets it for every Windows job), else x64."""
    name: str
    for name in ('GUI_FORMS_WINDOWS_ARCH', 'HARNESS_WINDOWS_ARCH'):
        value: str = os.environ.get(name, '').strip().lower()
        if value:
            if value not in ARCHES:
                raise SystemExit(f'{name} is x64 or arm64, not {value}')
            return value
    return 'x64'


def windows_target(arch: str) -> str:
    """The triple to build for: GUI_FORMS_WINDOWS_TARGET, which the toolchain file reads too
    (cmake/llvm-windows-msvc.cmake), naming a compiler's stx target, else ARCHES' own."""
    target: str = ARCHES[arch][0]
    given: str = os.environ.get('GUI_FORMS_WINDOWS_TARGET', '').strip()
    if given in ('', target):
        return target
    if given != target.replace('-pc-', '-stx-'):
        raise SystemExit(f'GUI_FORMS_WINDOWS_TARGET is {given}, which is not a target for {arch}')
    return given


def stamp_of(stxlib_commit: str, arch: str = 'x64') -> dict[str, str]:
    stamp: dict[str, str] = {'stxlib': stxlib_commit, 'llvm': LLVM_SOURCE_SHA256, 'arch': arch}
    if windows_target(arch) != ARCHES[arch][0]:
        stamp['target'] = windows_target(arch)
    name: str
    for name in STAMP_INPUTS:
        stamp[name] = hashlib.sha256((ROOT / name).read_bytes()).hexdigest()
    return stamp


def stamp_digest(stamp: dict[str, str]) -> str:
    """The cache key's digest of a stamp: what the runtime depends on, and nothing else."""
    digest: str = hashlib.sha256(json.dumps(stamp, sort_keys=True).encode('utf-8')).hexdigest()
    return digest


def command_key(arguments: argparse.Namespace) -> None:
    commit: str
    _, commit = stxlib_pin()
    digest: str = stamp_digest(stamp_of(commit, arguments.arch))
    print(f'own runtime key: STXlib {commit[:7]}, LLVM {LLVM_VERSION}, {arguments.arch}: {digest}', flush=True)
    github_output: str = os.environ.get('GITHUB_OUTPUT', '')
    if arguments.github_output and github_output:
        with open(github_output, 'a', encoding='utf-8') as output:
            output.write(f'key={digest}\n')


def fetch_stxlib(repository: str, commit: str, destination: Path) -> None:
    if not (destination / '.git').is_dir():
        destination.mkdir(parents=True, exist_ok=True)
        run('git', 'init', '-q', destination)
    run('git', '-C', destination, 'fetch', '-q', '--depth', '1', f'https://github.com/{repository}.git', commit)
    run('git', '-C', destination, 'checkout', '-q', '--force', commit)


def local_source_archive() -> Path | None:
    """The LLVM source archive this machine keeps (LLVM_SOURCE_VARIABLE), or None when none is named."""
    named: str = os.environ.get(LLVM_SOURCE_VARIABLE, '')
    if not named:
        return None
    archive: Path = Path(named)
    if not archive.is_file():
        raise RuntimeError(f'{LLVM_SOURCE_VARIABLE}={named} is not a file')
    return archive


def fetch_llvm_source(work: Path, parts: tuple[str, ...] = LLVM_SOURCE_PARTS) -> Path:
    """The LLVM source root under work, holding parts, extracted once from an
    archive checked against its sha256: the one LLVM_SOURCE_VARIABLE names,
    which is read and kept, else the release's, downloaded and removed."""
    source: Path = work / f'llvm-project-{LLVM_VERSION}.src'
    if (source / 'runtimes/CMakeLists.txt').is_file():
        return source
    kept: Path | None = local_source_archive()
    archive: Path = work / f'llvm-project-{LLVM_VERSION}.src.tar.xz' if kept is None else kept
    if not archive.is_file():
        print(f'downloading {LLVM_SOURCE_URL}', flush=True)
        partial: Path = archive.with_suffix('.partial')
        with urllib.request.urlopen(LLVM_SOURCE_URL, timeout=600) as response, partial.open('wb') as output:
            shutil.copyfileobj(response, output, 1 << 20)
        partial.replace(archive)
    digest: hashlib._Hash = hashlib.sha256()
    with archive.open('rb') as data:
        for block in iter(lambda: data.read(1 << 20), b''):
            digest.update(block)
    if digest.hexdigest() != LLVM_SOURCE_SHA256:
        if kept is None:
            archive.unlink()
        raise RuntimeError(f'{archive.name}: sha256 {digest.hexdigest()}, expected {LLVM_SOURCE_SHA256}')
    top: str = source.name + '/'
    with tarfile.open(archive, 'r:xz') as tar:
        members: list[tarfile.TarInfo] = [member for member in tar.getmembers()
                                          if member.name.startswith(top)
                                          and member.name[len(top):].startswith(parts)]
        tar.extractall(work, members=members, filter='data')
    if kept is None:
        archive.unlink()
    return source


def lld_link_candidates(clang: Path) -> list[Path]:
    """Where lld-link may be, in the toolchain files' order
    (cmake/llvm-windows-msvc.cmake, STXlib's tools/windows_libcxx/
    toolchain.cmake): clang's bin directory, the same after its links are
    followed, Homebrew's lld@23 keg beside llvm@23 (<prefix>/opt/llvm@23/bin
    -> <prefix>/opt/lld@23/bin, and <prefix>/Cellar/llvm@23/<version>/bin ->
    <prefix>/opt/lld@23/bin; Homebrew ships lld as its own formula since
    LLVM 23). PATH comes after these."""
    bin_directory: Path = clang.parent
    real_bin: Path = clang.resolve().parent
    candidates: list[Path] = [bin_directory / 'lld-link', real_bin / 'lld-link',
                              bin_directory.parent.parent / 'lld@23/bin/lld-link']
    if len(real_bin.parents) >= 4:
        candidates.append(real_bin.parents[3] / 'opt/lld@23/bin/lld-link')
    return candidates


def windows_tools() -> dict[str, Path]:
    """clang, clang++ and lld-link for a cross build, as far as this host has
    them: clang and clang++ from PATH, lld-link from GUI_FORMS_LLD_LINK, else
    lld_link_candidates, else PATH. A tool not found is left out, and the
    toolchain file's own search reports it."""
    tools: dict[str, Path] = {}
    name: str
    for name in ('clang', 'clang++'):
        found: str | None = shutil.which(name)
        if found is not None:
            tools[name] = Path(found).absolute()
    given: str = os.environ.get('GUI_FORMS_LLD_LINK', '')
    if given:
        tools['lld-link'] = Path(given)
        return tools
    candidate: Path
    for candidate in lld_link_candidates(tools['clang']) if 'clang' in tools else []:
        if candidate.is_file() and os.access(candidate, os.X_OK):
            tools['lld-link'] = candidate
            return tools
    on_path: str | None = shutil.which('lld-link')
    if on_path is not None:
        tools['lld-link'] = Path(on_path).absolute()
    return tools


# The cache names each toolchain file gives its tools: GUI.Forms'
# cmake/llvm-windows-msvc.cmake (_gf) and STXlib's tools/windows_libcxx/
# toolchain.cmake (_stx).
TOOL_ENTRIES: dict[str, tuple[str, str]] = {'clang': ('clang', 'LLVM C driver'),
                                            'clang++': ('clangxx', 'LLVM C++ driver'),
                                            'lld-link': ('lld_link', 'LLVM COFF linker')}


def cross_toolchain(path: Path, real: Path, prefix: str, tools: dict[str, Path] | None = None,
                    arch: str = 'x64') -> Path:
    """A toolchain file that names the Windows target system and this host's
    tools, then reads real. The tools are cache entries set here (prefix:
    '_gf' or '_stx'), not -D options: every try_compile project rereads this
    file with a fresh cache, and build_libcxx.sh passes no -D of ours. A -D
    given on the command line still wins (no FORCE)."""
    if tools is None:
        tools = windows_tools()
    lines: list[str] = ['set(CMAKE_SYSTEM_NAME Windows)', f'set(CMAKE_SYSTEM_PROCESSOR {ARCHES[arch][1]})']
    tool: str
    for tool, (suffix, description) in TOOL_ENTRIES.items():
        if tool in tools:
            lines.append(f'set({prefix}_{suffix} "{tools[tool].as_posix()}" CACHE FILEPATH "{description}")')
    lines.append(f'include("{real.as_posix()}")')
    path.write_text('\n'.join(lines) + '\n', encoding='utf-8')
    return path


def build_libcxx(stxlib: Path, llvm_source: Path, out: Path, jobs: int, arch: str = 'x64') -> Path:
    # LLVM 23's libc++ selects /std:c++latest from the simulated ABI.
    # clang++ targets the MSVC ABI too, but takes the GNU spelling -std=c++26.
    # Correct the one option selector in our private verified extraction.
    # Leave ABI selection alone. A retry may reuse this source directory.
    project = llvm_source / 'libcxx/CMakeLists.txt'
    text = project.read_text(encoding='utf-8')
    old = 'if (LIBCXX_TARGETING_CLANG_CL)'
    new = 'if (LIBCXX_TARGETING_CLANG_CL AND CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")'
    if text.count(old) == 1:
        project.write_text(text.replace(old, new), encoding='utf-8', newline='\n')
    elif text.count(new) != 1:
        raise RuntimeError('unexpected LLVM libc++ standard selection')
    prefix: Path = out / 'libcxx'
    tools: Path = stxlib / 'tools/windows_libcxx'
    # The pinned runtime owns exception records. LLVM 23's SDK implementation
    # uses a different record owner and requires the Microsoft CRT headers.
    # Replace only this private translation unit fragment in the build copy.
    shutil.copyfile(tools / 'exception_pointer_stx.ipp',
                    llvm_source / 'libcxx/src/support/runtime/exception_pointer_msvc.ipp')
    script: Path = tools / 'build_libcxx.sh'
    if platform.system() != 'Windows':
        # The script names its own toolchain file; the cross copy names a
        # wrapper of it and keeps the STXlib root it would compute.
        cross: Path = cross_toolchain(out / 'libcxx-cross.cmake', tools / 'toolchain.cmake', '_stx', arch=arch)
        text: str = script.read_text(encoding='utf-8')
        text = text.replace('-DCMAKE_TOOLCHAIN_FILE="$here/toolchain.cmake"',
                            f'-DCMAKE_TOOLCHAIN_FILE="{cross.as_posix()}"')
        text = re.sub(r'^root=.*$', f'root="{stxlib.as_posix()}"', text, count=1, flags=re.MULTILINE)
        script = out / 'build_libcxx_cross.sh'
        script.write_text(text, encoding='utf-8')
    shutil.rmtree(out / 'libcxx-tree', ignore_errors=True)
    # A fresh prefix: CMake's install writes the new headers over the old and
    # removes nothing, so a header an earlier LLVM shipped and this one
    # dropped (libc++'s own ctype.h, fenv.h, float.h and inttypes.h, gone
    # since its C headers come from the C library) would stay and shadow the
    # C library's: <cctype> refuses a libc++ <ctype.h>.
    shutil.rmtree(prefix, ignore_errors=True)
    # TARGET: the triple STXlib's build_libcxx.sh passes to its toolchain file.
    environment: dict[str, str] = dict(os.environ, LLVM_SRC=llvm_source.as_posix(),
                                       BUILD_DIR=(out / 'libcxx-tree').as_posix(), PREFIX=prefix.as_posix(),
                                       JOBS=str(jobs), TARGET=windows_target(arch))
    run('sh', script, environment=environment)
    # The licence every image that embeds libc++ ships (CMakeLists.txt
    # installs it as libc++-LICENSE.txt).
    shutil.copyfile(llvm_source / 'libcxx/LICENSE.TXT', prefix / 'LICENSE.TXT')
    return prefix


def build_own_runtime(stxlib: Path, libcxx: Path, llvm_source: Path, out: Path, arch: str = 'x64') -> Path:
    tree: Path = out / 'own-runtime'
    toolchain: Path = ROOT / 'cmake/llvm-windows-msvc.cmake'
    if platform.system() != 'Windows':
        toolchain = cross_toolchain(out / 'gui-forms-cross.cmake', toolchain, '_gf', arch=arch)
    shutil.rmtree(tree, ignore_errors=True)
    run('cmake', '-S', stxlib / 'src/hosted/windows/own_runtime', '-B', tree, '-G', 'Ninja',
        '-DCMAKE_BUILD_TYPE=Release', f'-DCMAKE_TOOLCHAIN_FILE={toolchain.as_posix()}',
        f'-DGUI_FORMS_WINDOWS_ARCH={arch}',
        '-DGUI_FORMS_MSVC_RUNTIME=OWN', f'-DGUI_FORMS_OWN_RUNTIME_SOURCE={stxlib.as_posix()}',
        f'-DGUI_FORMS_LIBCXX_PREFIX={libcxx.as_posix()}',
        f'-DSTXLIB_LLVM_LIBC_SOURCE={(llvm_source / "libc").as_posix()}')
    run('cmake', '--build', tree)
    return tree


def settings(out: Path, arch: str = 'x64') -> dict[str, str]:
    return {'GUI_FORMS_OWN_RUNTIME_SOURCE': (out / 'stxlib').as_posix(),
            'GUI_FORMS_OWN_RUNTIME_PREFIX': (out / 'own-runtime').as_posix(),
            'GUI_FORMS_LIBCXX_PREFIX': (out / 'libcxx').as_posix(),
            'GUI_FORMS_WINDOWS_ARCH': arch}


def command_build(arguments: argparse.Namespace) -> None:
    out: Path = arguments.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    repository: str
    commit: str
    repository, commit = stxlib_pin()
    arch: str = arguments.arch
    stamp: dict[str, str] = stamp_of(commit, arch)
    stamp_path: Path = out / 'stamp.json'
    current: bool = (stamp_path.is_file()
                     and json.loads(stamp_path.read_text(encoding='utf-8')) == stamp
                     and (out / 'own-runtime/lib/stxlib_libc.lib').is_file()
                     and (out / 'libcxx/lib/libc++.lib').is_file()
                     and (out / 'libcxx/LICENSE.TXT').is_file())
    if current:
        print(f'own runtime: reused (STXlib {commit[:7]}, LLVM {LLVM_VERSION}, {arch})', flush=True)
    else:
        stamp_path.unlink(missing_ok=True)
        fetch_stxlib(repository, commit, out / 'stxlib')
        llvm_source: Path = fetch_llvm_source(out)
        libcxx: Path = build_libcxx(out / 'stxlib', llvm_source, out, arguments.jobs, arch)
        build_own_runtime(out / 'stxlib', libcxx, llvm_source, out, arch)
        # The source and the libc++ build tree are not needed again.
        shutil.rmtree(llvm_source, ignore_errors=True)
        shutil.rmtree(out / 'libcxx-tree', ignore_errors=True)
        stamp_path.write_text(json.dumps(stamp, indent=2) + '\n', encoding='utf-8')
        print(f'own runtime: built (STXlib {commit[:7]}, LLVM {LLVM_VERSION}, {arch})', flush=True)
    values: dict[str, str] = settings(out, arch)
    name: str
    value: str
    for name, value in values.items():
        print(f'{name}={value}')
    github_env: str = os.environ.get('GITHUB_ENV', '')
    if arguments.github_env and github_env:
        with open(github_env, 'a', encoding='utf-8') as output:
            for name, value in values.items():
                output.write(f'{name}={value}\n')


def cache_values(tree: Path) -> dict[str, str]:
    values: dict[str, str] = {}
    line: str
    for line in (tree / 'CMakeCache.txt').read_text(encoding='utf-8', errors='replace').splitlines():
        match: re.Match[str] | None = re.match(r'^([A-Za-z0-9_]+):[A-Z]+=(.*)$', line)
        if match is not None:
            values[match.group(1)] = match.group(2)
    return values


def normal(path: str) -> str:
    return os.path.normcase(os.path.normpath(path.strip().replace('\\', '/'))).replace('\\', '/')


def check_include_list(tree: Path) -> list[str]:
    """Problems with the C++ #include search list the tree's compiler uses."""
    values: dict[str, str] = cache_values(tree)
    compiler: str = values['CMAKE_CXX_COMPILER']
    flags: list[str] = shlex.split(values.get('CMAKE_CXX_FLAGS', ''))
    target: str = values.get('CMAKE_CXX_COMPILER_TARGET', 'x86_64-pc-windows-msvc')
    result: subprocess.CompletedProcess[str] = subprocess.run(
        [compiler, f'--target={target}', *flags, '-v', '-E', '-x', 'c++', '-o', os.devnull, '-'],
        input='', capture_output=True, text=True, check=True)
    listing: list[str] = []
    inside: bool = False
    line: str
    for line in result.stderr.splitlines():
        if line.startswith('#include <...> search starts here:'):
            inside = True
        elif line.startswith('End of search list.'):
            inside = False
        elif inside:
            listing.append(line.strip())
    resource: str = subprocess.run([compiler, f'--target={target}', '-print-resource-dir'], capture_output=True,
                                   text=True, check=True).stdout.strip()
    source: str = values.get('GUI_FORMS_OWN_RUNTIME_SOURCE', '')
    expected: list[str] = [normal(values.get('GUI_FORMS_LIBCXX_PREFIX', '') + '/include/c++/v1'),
                           normal(resource + '/include'),
                           normal(source + '/src/hosted/windows/crt/include'),
                           normal(source + '/src/hosted/windows/api/include')]
    print('#include <...> search list (clang -v):', flush=True)
    for line in listing:
        print('  ' + line)
    problems: list[str] = []
    if [normal(entry) for entry in listing] != expected:
        problems.append('the #include search list is not libc++, clang resource, STXlib C library, STXlib '
                        'Windows API: ' + '; '.join(listing))
    return problems


def check_link_maps(tree: Path) -> list[str]:
    """Problems in the tree's link maps: a line naming a forbidden folder.

    The second, independent look: lld's map names every object and section
    an image holds; check_link_commands gives the libraries' paths."""
    # lld-link /lldmap writes <image>.map beside <image>.exe or .dll; other .map
    # files (export version scripts) are not link maps.
    maps: list[Path] = sorted(path for path in tree.rglob('*.map')
                              if path.with_suffix('.exe').is_file() or path.with_suffix('.dll').is_file())
    problems: list[str] = []
    if not maps:
        return ['no link map under ' + str(tree) + ' (configure with -DGUI_FORMS_LINK_MAP=ON)']
    link_map: Path
    for link_map in maps:
        text: str = link_map.read_text(encoding='utf-8', errors='replace')
        line: str
        for line in text.splitlines():
            if FORBIDDEN_FOLDERS.search(line):
                problems.append(f'{link_map.relative_to(tree)}: {line.strip()}')
                break
    print(f'link maps: {len(maps)}, none naming a forbidden folder', flush=True)
    return problems


def link_responses(build_file: Path) -> dict[str, str]:
    """What each link's response file holds, by its RSP_FILE, from build.ninja.

    Ninja writes a response file just before its command and removes it once
    the command succeeds, so it is read where ninja reads it: CMake's link
    rules hold $LINK_PATH and $LINK_LIBRARIES there (the objects, $in, name no
    library). Ninja's escapes ($ , $:, $$) are undone.
    """
    responses: dict[str, str] = {}
    if not build_file.is_file():
        return responses
    values: dict[str, str] = {}

    def close() -> None:
        name: str | None = values.get('RSP_FILE')
        if name is not None:
            responses[name.replace('\\', '/')] = values.get('LINK_PATH', '') + ' ' + values.get('LINK_LIBRARIES', '')

    line: str
    for line in build_file.read_text(encoding='utf-8', errors='replace').splitlines():
        if line.startswith('build '):
            close()
            values = {}
        elif line.startswith('  ') and ' = ' in line:
            key, value = line.strip().split(' = ', 1)
            values[key] = value.replace('$ ', ' ').replace('$:', ':').replace('$$', '$')
    close()
    return responses


def check_link_commands(tree: Path) -> list[str]:
    """Problems in the tree's link commands (ninja -t commands).

    With -nostdlib and /NODEFAULTLIB (cmake/llvm-windows-msvc-own.cmake) a
    link reads only what its command names, so the commands are the complete
    list of libraries: none may lie in a forbidden folder, and the links must
    name the own runtime's C library (stxlib_libc.lib) and libc++ (libc++.lib), and none may name
    ucrtbase.lib.
    lld's map lists archive members without their archive, so it cannot.
    """
    listing: str = subprocess.run(['ninja', '-C', str(tree), '-t', 'commands'], capture_output=True, text=True,
                                  check=True).stdout
    links: list[str] = [line for line in listing.splitlines()
                        if '-fuse-ld=lld' in line or 'lld-link' in line]
    responses: dict[str, str] = link_responses(tree / 'build.ninja')
    libraries: set[str] = set()
    problems: list[str] = []
    line: str
    for line in links:
        # A long link keeps its objects and libraries in a response file
        # (CMake's Ninja rspfile, "@<file>" in the command): its words are
        # the command's too.
        words: list[str] = [match.group(1) or match.group(2)
                            for match in re.finditer(r'"([^"]+)"|(\S+)', line)]
        expanded: list[str] = []
        word: str
        for word in words:
            if word.startswith('@'):
                response = responses.get(word[1:].replace('\\', '/'))
                if response is None:
                    problems.append(f'a link reads {word}, which build.ninja does not describe')
                    continue
                expanded.extend(match.group(1) or match.group(2) for match in re.finditer(r'"([^"]+)"|(\S+)', response))
            else:
                expanded.append(word)
        token: str
        for token in expanded:
            value: str = token.split(':', 1)[1] if token.upper().startswith('/LIBPATH:') else token
            if value.lower().endswith(('.lib', '.a')) or token.upper().startswith('/LIBPATH:'):
                if FORBIDDEN_FOLDERS.search(value):
                    problems.append('a link names ' + value)
                libraries.add(Path(value.replace('\\', '/')).name.lower())
    print(f'link commands: {len(links)}; libraries named: {", ".join(sorted(libraries))}', flush=True)
    required: str
    for required in ('stxlib_libc.lib', 'libc++.lib'):
        if required not in libraries:
            problems.append(f'no link names {required}: not an own-runtime link')
    if 'ucrtbase.lib' in libraries:
        problems.append('a link names ucrtbase.lib: the C library is stxlib_libc.lib')
    return problems


def command_evidence(arguments: argparse.Namespace) -> None:
    tree: Path = arguments.build.resolve()
    problems: list[str] = check_include_list(tree) + check_link_commands(tree) + check_link_maps(tree)
    sys.path.insert(0, str(ROOT / 'tools'))
    from ci_build import check_windows_sdk_imports
    # TC-5: no program or DLL of the tree, nor of --dlls, imports a C or C++ runtime DLL.
    folders: list[Path] = [tree]
    if arguments.dlls is not None and arguments.dlls.resolve() != tree:
        folders.append(arguments.dlls.resolve())
    folder: Path
    for folder in folders:
        try:
            check_windows_sdk_imports(folder)
        except RuntimeError as error:
            problems.append(str(error))
    problem: str
    for problem in problems:
        print('own runtime evidence: ' + problem, file=sys.stderr)
    if problems:
        raise SystemExit(1)
    print('own runtime evidence: headers, libraries and DLL imports are the own runtime\'s only', flush=True)


def main() -> None:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(description=__doc__,
                                                              formatter_class=argparse.RawDescriptionHelpFormatter)
    commands: argparse._SubParsersAction = parser.add_subparsers(dest='command', required=True)
    build: argparse.ArgumentParser = commands.add_parser('build', help='build the own runtime into --out')
    build.add_argument('--out', type=Path, required=True)
    build.add_argument('--jobs', type=int, default=os.cpu_count() or 4)
    build.add_argument('--github-env', action='store_true', help='append the settings to $GITHUB_ENV')
    build.add_argument('--arch', choices=tuple(ARCHES), default=None,
                       help='the Windows target (default: GUI_FORMS_WINDOWS_ARCH, else HARNESS_WINDOWS_ARCH, else x64)')
    key: argparse.ArgumentParser = commands.add_parser('key', help="print the digest of a build's stamp")
    key.add_argument('--arch', choices=tuple(ARCHES), default=None, help='as for build')
    key.add_argument('--github-output', action='store_true', help='append key=<digest> to $GITHUB_OUTPUT')
    evidence: argparse.ArgumentParser = commands.add_parser('evidence', help='prove a tree used the own runtime')
    evidence.add_argument('--build', type=Path, required=True, help='a configured and built tree')
    evidence.add_argument('--dlls', type=Path, help='a folder whose DLLs\' and programs\' imports are checked')
    arguments: argparse.Namespace = parser.parse_args()
    if arguments.command in ('build', 'key') and arguments.arch is None:
        arguments.arch = default_arch()
    if arguments.command == 'build':
        command_build(arguments)
    elif arguments.command == 'key':
        command_key(arguments)
    else:
        command_evidence(arguments)


if __name__ == '__main__':
    main()
