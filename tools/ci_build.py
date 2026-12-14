#!/usr/bin/env python3
"""Build the standalone toolkit in the consumer-compatible CI layout, install
it, check the install, and pack the test cache.

The tests live in malkuth-software/gui_forms_tests (owner, 2026-10-29 and
2026-11-17) and build against the test cache this build packs
(tools/test_cache.py; cmake/TestCache.cmake): the installed SDK, the
headers, and every library, object library and program of the tree. This
build runs no test of its own: its smoke check is the installed SDK's
(the notice and import checks, and the installed reference examples).

GUI.Forms' own build driver: its fetch scripts, configure options, SDK
checks. The product-independent steps (run, configure,
test selection, sanitizer options, build records) are template_harness's
harness/ci_build_steps.py, reached through tools/harness_link.py (the
harness beside this checkout, at the commit harness.lock pins). File Manager
imports configure_tree, sanitizer_options and SANITIZER_LINK_FLAGS from
this module, so they stay importable here. The configure options and the
host preparation are tools/toolkit_configure.py's, which the source SDK's
tools/build_sdk.py also uses without the harness.
"""
from __future__ import annotations
import argparse
import json
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys
import tarfile
import time

import harness_link  # noqa: F401  (puts the harness's tools on sys.path)
from ci_compile_shard import compile_shard as compile_shard_objects
from ci_compile_shard import parse_shard
from ci_build_steps import (BUILT_EVERYTHING, BUILT_NOTHING, BUILT_SELECTED, DEBUG_INFO_FLAGS,  # noqa: F401
                            DEBUG_INFO_VARIABLE, SANITIZER_FLAGS, SANITIZER_LINK_FLAGS, build_record_path,
                            configure_tree, debug_info_mode, run, sanitizer_options, write_build_record)
from toolkit_configure import (HOST_OPTION_NAMES, host_label, host_options, linux_cross, prepare_host,  # noqa: F401
                               stx_options,
                               toolchain_options, toolkit_options)

ROOT: Path = Path(__file__).resolve().parents[2]


def check_windows_sdk_imports(sdk: Path) -> None:
    """Fail when a DLL or program under `sdk` imports a compiler runtime DLL.

    Every Windows binary links libc++ and STXlib's runtime statically
    (cmake/llvm-windows-msvc-own.cmake), so a DLL or program imports
    Windows system DLLs, ucrtbase.dll and GUI.Forms' own DLLs only; the
    forbidden names (Microsoft, GCC and LLVM runtimes, the api-ms-win-crt
    forwarders) are package_notices.py's. CMake's and meson's own probes
    (CMakeFiles, meson-private: compiler checks linked with the tools'
    defaults, never shipped) are not looked at. Prints each image's non-system imports. A program
    that consumes GUI.Forms points own_runtime.py evidence --dlls at its
    build tree to check its programs the same way.
    """
    from package_notices import WINDOWS_FORBIDDEN_RUNTIME_DLL, WINDOWS_SYSTEM_DLLS
    # llvm-objdump first: it reads every target's images, and a bare objdump on PATH can be a GNU
    # binutils of another architecture (the windows-11-arm runner's C:\mingw64\bin reads no ARM64 image).
    objdump: str | None = shutil.which('llvm-objdump') or shutil.which('objdump')
    if objdump is None:
        raise RuntimeError('llvm-objdump (or objdump) is needed to check the installed DLLs')
    dlls: list[Path] = sorted(path for pattern in ('*.dll', '*.exe') for path in sdk.rglob(pattern)
                              if not {'CMakeFiles', 'meson-private'} & set(path.relative_to(sdk).parts))
    if not dlls:
        raise RuntimeError('no DLL or program under ' + str(sdk))
    dll: Path
    for dll in dlls:
        listing: str = subprocess.run([objdump, '-p', str(dll)], check=True, capture_output=True,
                                      text=True).stdout
        names: list[str] = re.findall(r'DLL Name:\s*(\S+)', listing)
        own: list[str] = []
        name: str
        for name in names:
            key: str = name.lower()
            if WINDOWS_FORBIDDEN_RUNTIME_DLL.fullmatch(name):
                raise RuntimeError(f'{dll.name} imports the runtime {name}')
            if key in WINDOWS_SYSTEM_DLLS or key.startswith(('api-ms-win-', 'ext-ms-win-')):
                continue
            own.append(name)
        print(f'installed {dll.relative_to(sdk)}: imports {", ".join(own) if own else "system DLLs only"}', flush=True)


def check_installed_notices(sdk: Path) -> None:
    """Fail unless the installed SDK carries THIRD_PARTY_NOTICES.md and no GPL
    text (the rules of package_notices.py). FreeType is no longer built
    (STXlib's glyph library since 2026-11-16), so no FreeType credit is
    required."""
    from package_notices import GPL_TITLE, NOTICES_NAME
    licences: Path = sdk / 'share' / 'licenses' / 'GUIForms'
    notices: Path = licences / NOTICES_NAME
    if not notices.is_file():
        raise RuntimeError(f'the installed SDK lacks {notices}')
    path: Path
    for path in sorted(licences.rglob('*')):
        if 'gpl' in path.name.lower():
            raise RuntimeError(f'the installed SDK ships {path.name}')
        if path.is_file() and GPL_TITLE.search(path.read_text(encoding='utf-8', errors='replace')):
            raise RuntimeError(f'the installed {path.name} carries a GNU General Public License text')
    print(f'installed notices checked: {notices.relative_to(sdk)}', flush=True)


def report_stx_package(toolkit: Path, restored: bool) -> None:
    """Say whether configuring toolkit built the stx package or linked one.

    restored: CI restored the package from a cache keyed by its inputs. A
    restored package that configuring still rebuilt means the key misses an
    input of the package's stamp (cmake/Stx.cmake), so CI is warned.
    """
    if not (toolkit / 'stx-package-built.txt').is_file():
        print('stx package: linked, nothing of stx compiled', flush=True)
        return
    print('stx package: built while configuring (logs: stx-configure.log, stx-build.log)', flush=True)
    if restored:
        print('::warning::the restored stx package was rebuilt: the cache key misses an input of its stamp '
              '(cmake/Stx.cmake)', flush=True)


# The most distinct error lines a failed build prints at its end.
KEEP_GOING_SUMMARY: int = 200
def print_build_errors(log_path: Path) -> None:
    """Prints the distinct compiler error lines of a failed build's log, in
    the order they first appear, up to KEEP_GOING_SUMMARY."""
    seen: set[str] = set()
    errors: list[str] = []
    line: str
    for line in log_path.read_text(encoding='utf-8', errors='replace').splitlines():
        if ' error: ' not in line and not line.startswith('error: '):
            continue
        if line in seen:
            continue
        seen.add(line)
        errors.append(line)
    print(f'build failed: {len(errors)} distinct error lines', flush=True)
    shown: str
    for shown in errors[:KEEP_GOING_SUMMARY]:
        print(shown, flush=True)


# The wall-clock times of a tree's last logged build (milliseconds since the
# Unix epoch): tools/ninja_phases.py places the .ninja_log's relative times on
# the clock with them, to line a quiet stretch up with resource samples
# (tools/windows_resource_sampler.ps1). Ninja exits as its last edge ends, so
# finished_ms is that edge's end.
BUILD_CLOCK_NAME: str = 'build-clock.json'


def write_build_clock(toolkit: Path, started_ms: int, finished_ms: int) -> None:
    """Writes toolkit/BUILD_CLOCK_NAME with the build's start and end, replacing an earlier one."""
    clock: dict[str, int] = {'started_ms': started_ms, 'finished_ms': finished_ms}
    (toolkit / BUILD_CLOCK_NAME).write_text(json.dumps(clock) + '\n', encoding='utf-8')


def build_logged(toolkit: Path, sanitize: bool, *arguments: str) -> None:
    """Runs `cmake --build toolkit` with `arguments`, echoing its output and
    keeping it in toolkit/build-output.log, then checks the warnings it
    reports against tools/warning_baseline.json (cmake/Hardening.cmake,
    owner decision D11). The sanitized build's warnings are not counted: its
    flags differ from the baseline's. A build failure raises before the check.

    Ninja keeps going past a failed command (-k 0, every tree here is
    configured with -G Ninja), so one run reports every compile error, and a
    failed build ends with the distinct error lines (KEEP_GOING_SUMMARY)."""
    log_path: Path = toolkit / 'build-output.log'
    command: list[str] = ['cmake', '--build', str(toolkit), *arguments, '--', '-k', '0']
    print(' '.join(command), flush=True)
    line: str
    started_ms: int = time.time_ns() // 1000000
    with log_path.open('w', encoding='utf-8', errors='replace') as log:
        process: subprocess.Popen[str] = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                                          text=True, encoding='utf-8', errors='replace')
        assert process.stdout is not None
        # Each line is flushed as it arrives, so the job log's timestamps
        # are when ninja finished each edge, not when a block of output
        # filled (a silence in the log is then a silence in the build).
        for line in process.stdout:
            sys.stdout.write(line)
            sys.stdout.flush()
            log.write(line)
        status: int = process.wait()
    sys.stdout.flush()
    write_build_clock(toolkit, started_ms, time.time_ns() // 1000000)
    if status != 0:
        print_build_errors(log_path)
        raise subprocess.CalledProcessError(status, command)
    if sanitize:
        return
    run(sys.executable, '-B', ROOT / 'gui_forms/tools/warning_baseline.py', 'check', '--log', log_path,
        '--build-dir', toolkit)


def check_allocator_probes(toolkit: Path, host: str) -> None:
    """Runs the proof that gui_forms_use_library_allocator binds
    (tools/allocator_probe/allocator_probe.cpp): the opted-in probe's
    operator new must be STXlib's allocator (left out under a sanitizer), the
    control's the toolchain's. Either failing fails the build."""
    suffix: str = '.exe' if host == 'windows' else ''
    for name in ('gui_forms_allocator_probe', 'gui_forms_allocator_probe_control'):
        run(toolkit / (name + suffix))


def cert_tidy_wanted(host: str, sanitize: bool, platform_label: str) -> bool:
    """Whether this build runs the CERT clang-tidy gate (tools/check_cert_tidy.py):
    the plain Linux x64 tree in CI, once per run. One host suffices for
    cert-err58-cpp, cert-err33-c and bugprone-exception-escape, which read
    each unit's own text; the
    tidy is LLVM 23's, beside the compiler (clang-tidy-23 in the Linux
    toolkit packages)."""
    wanted: bool = (host == 'linux' and not sanitize and platform_label == 'linux-x64'
                    and os.environ.get('GITHUB_ACTIONS') == 'true')
    return wanted


def stxc_passes_wanted(host: str, sanitize: bool, platform_label: str) -> bool:
    """Whether this build runs the STXC sweeping passes' clang gates
    (tools/stxc_passes, audit D1 and D2): the plain Linux x64 tree in CI, once
    per run. Its LLVM 23 development packages build stxc_rewrite, and the
    clang-tidy beside the compiler reads the compilation database."""
    wanted: bool = (host == 'linux' and not sanitize and platform_label == 'linux-x64'
                    and os.environ.get('GITHUB_ACTIONS') == 'true')
    return wanted


def cert_tidy_base() -> str:
    """The ref a CI run's tidy gate compares with: a pull request's test merge
    commit's first parent (its base; the checkout fetches depth 2), so only
    the units the pull request can affect are checked; '' (every unit) for a
    push to main and every other event, the 30-minute budget's full pass."""
    return 'HEAD^1' if os.environ.get('GITHUB_EVENT_NAME') == 'pull_request' else ''


def check_cert_tidy(toolkit: Path, jobs: int, shard: tuple[str, ...] = ()) -> None:
    """Runs the CERT clang-tidy gate's own tests, then the gate over the built
    tree's compilation database; a finding, or a tidy that cannot run, fails
    the build (STXC A6, A7)."""
    run(sys.executable, '-B', '-m', 'unittest', 'discover', '-s', ROOT / 'gui_forms/tools',
        '-p', 'test_check_cert_tidy.py')
    base: str = cert_tidy_base()
    selection: list[str] = ['--changed-from', base] if base else []
    run(sys.executable, '-B', ROOT / 'gui_forms/tools/check_cert_tidy.py', '--build', toolkit,
        '--jobs', jobs, *selection, *shard)


def analyzer_base() -> str:
    """The ref the analyser gate (tools/check_analyzer.py) compares with: the
    first parent for a pull request, a merge group and a push to main (the
    units the change can affect; the checkout has full history), and '' for
    the daily scheduled run and a dispatch, which analyse every unit (STXC F6)."""
    event: str = os.environ.get('GITHUB_EVENT_NAME', '')
    return 'HEAD^1' if event in ('pull_request', 'merge_group', 'push') else ''


def check_analyzer(toolkit: Path, jobs: int, shard: tuple[str, ...] = ()) -> None:
    """Runs the analyser gate's own tests, then the gate over the built tree's
    compilation database; a finding missing from tools/analyzer_baseline.txt,
    or a tidy that cannot run, fails the build (STXC F6)."""
    run(sys.executable, '-B', '-m', 'unittest', 'discover', '-s', ROOT / 'gui_forms/tools',
        '-p', 'test_check_analyzer.py')
    base: str = analyzer_base()
    selection: list[str] = ['--changed-from', base] if base else []
    run(sys.executable, '-B', ROOT / 'gui_forms/tools/check_analyzer.py', '--build', toolkit,
        '--jobs', jobs, *selection, *shard)
def check_stxc_passes(toolkit: Path, jobs: int, shard: tuple[str, ...] = ()) -> None:
    """Builds stxc_rewrite and runs every STXC pass's gate over the built tree;
    a finding missing from its pass's baseline, or a stale entry, fails the
    build. A pull request checks only the units its change can affect."""
    script: Path = ROOT / 'gui_forms/tools/stxc_passes/stxc_passes.py'
    run(sys.executable, '-B', script, 'build-tool', '--llvm-dir', '/usr/lib/llvm-23/lib/cmake/llvm')
    selection: list[str] = []
    if os.environ.get('GITHUB_EVENT_NAME') == 'pull_request':
        selection = ['--changed-from', 'HEAD^1']
    run(sys.executable, '-B', script, 'check', '--build', toolkit, '--jobs', jobs, *selection, *shard)


def check_subdirectory_consumer(host: str, build: Path, toolkit: Path, jobs: int, stx_package_dir: str,
                                run_probe: bool = True) -> None:
    """Builds tools/subdirectory_consumer, a project that adds GUI.Forms with
    add_subdirectory and opts its program into the library allocator, and
    runs that program (unless run_probe is false: a cross build, whose run
    pack carries it), the allocator probe, which fails unless the
    replacement is live. Only the probe and what it links are built. It links
    the stx package the toolkit's build made or linked (GUI_FORMS_STX_PREFIX:
    as is, never rebuilt), with the same package choices (skia, and vorbis
    through the audio service's stx decoder)."""
    stx_prefix: str = os.environ.get('GUI_FORMS_STX_PREFIX', '') or stx_package_dir or str(toolkit / 'stx-package')
    consumer: Path = build / 'subdirectory-consumer'
    run('cmake', '-S', ROOT / 'gui_forms/tools/subdirectory_consumer', '-B', consumer, '-G', 'Ninja',
        '-DCMAKE_BUILD_TYPE=Release', *toolchain_options(ROOT / 'gui_forms'),
        '-DGUI_FORMS_SOURCE_DIR=' + (ROOT / 'gui_forms').resolve().as_posix(),
        '-DGUI_FORMS_BUILD_AUDIO=ON', '-DGUI_FORMS_AUDIO_VORBIS_BACKEND=stx',
        # The probe needs neither; leaving them out keeps the second
        # configure short.
        '-DGUI_FORMS_LOCALIZABLE_PLUGIN=OFF', '-DGUI_FORMS_BUILD_GALLERY_MODEL=OFF',
        *host_options(host), *stx_options(stx_prefix, ''))
    run('cmake', '--build', consumer, '--parallel', str(jobs), '--target', 'subdirectory_consumer_probe')
    if run_probe:
        suffix: str = '.exe' if host == 'windows' else ''
        run(consumer / ('subdirectory_consumer_probe' + suffix))


def run_examples(build: Path, toolkit: Path) -> None:
    """The installed reference examples' tests, then every demonstrator's
    --mcp-fcfs launch check (CMake lists them in demonstrators.txt when the
    automation is built): the toolkit's smoke run, after the SDK is
    installed and the examples are built against it."""
    run('ctest', '--test-dir', build / 'installed-reference-examples', '--output-on-failure')
    demonstrators: Path = toolkit / 'demonstrators.txt'
    if demonstrators.is_file():
        programs: list[str] = [line for line in demonstrators.read_text(encoding='utf-8').splitlines() if line]
        if programs:
            # Each one opts into the library allocator (CMakeLists.txt), and
            # the check fails a program whose opt-in is not live.
            run(sys.executable, '-B', ROOT / 'gui_forms/tools/check_mcp_launch.py',
                '--require-library-allocator', *programs)


# The run pack (--cross-pack, --run-pack): what a cross build built and its
# build host cannot run, for the test host that can. Paths are relative to
# the workspace (ROOT), which is the same on both hosts (the test host's
# runner lives at the build host's path), so the absolute paths CTest and
# the programs recorded still hold.
RUN_PACK_MANIFEST: str = '.ci/run-pack/PACK.json'


def run_inputs(build: Path, toolkit: Path) -> list[Path]:
    """Everything the run phase (run_packed) reads from the build: the
    allocator probes, the installed SDK and the reference examples built on
    it, the subdirectory consumer's probe, the demonstrators and every
    shared library of the tree they load. One list for the packer and the
    runner, so a pack never lacks what its run reads."""
    inputs: list[Path] = [toolkit / 'gui_forms_allocator_probe', toolkit / 'gui_forms_allocator_probe_control',
                          build / 'gui-forms-sdk', build / 'installed-reference-examples',
                          build / 'subdirectory-consumer/subdirectory_consumer_probe']
    demonstrators: Path = toolkit / 'demonstrators.txt'
    if demonstrators.is_file():
        inputs.append(demonstrators)
        line: str
        for line in demonstrators.read_text(encoding='utf-8').splitlines():
            if line:
                inputs.append(Path(line))
    library: Path
    for library in sorted(toolkit.rglob('*.so*')):
        if library.is_file() and 'CMakeFiles' not in library.parts and (
                library.name.endswith('.so') or '.so.' in library.name):
            inputs.append(library)
    return inputs


def relative_to_root(path: Path) -> str:
    try:
        return path.resolve().relative_to(ROOT.resolve()).as_posix()
    except ValueError:
        raise SystemExit(f'ci_build.py: {path} is outside the workspace {ROOT}; a run pack holds workspace '
                         'paths only') from None


def checkout_revision() -> str:
    return subprocess.run(['git', '-C', str(ROOT / 'gui_forms'), 'rev-parse', 'HEAD'], check=True,
                          capture_output=True, text=True).stdout.strip()


def skip_objects(member: tarfile.TarInfo) -> tarfile.TarInfo | None:
    """Leaves out what no run reads: object files and CMake's scratch."""
    if member.name.endswith(('.o', '.obj', '.ninja_deps', '.ninja_log')) or '/CMakeFiles/' in member.name:
        return None
    return member


def write_run_pack(build: Path, toolkit: Path, platform_label: str, out: Path) -> None:
    """Packs run_inputs into out (tar.gz), with RUN_PACK_MANIFEST naming the
    platform, the gui_forms revision and every input."""
    inputs: list[Path] = run_inputs(build, toolkit)
    missing: list[str] = [str(path) for path in inputs if not path.exists()]
    if missing:
        raise SystemExit('ci_build.py --cross-pack: the build lacks ' + ', '.join(missing))
    names: list[str] = [relative_to_root(path) for path in inputs]
    manifest: dict[str, object] = {'schema': 1, 'platform': platform_label, 'revision': checkout_revision(),
                                   'build': relative_to_root(build), 'toolkit': relative_to_root(toolkit),
                                   'inputs': names}
    manifest_path: Path = ROOT / RUN_PACK_MANIFEST
    manifest_path.parent.mkdir(parents=True, exist_ok=True)
    manifest_path.write_text(json.dumps(manifest, indent=2) + '\n', encoding='utf-8')
    out.parent.mkdir(parents=True, exist_ok=True)
    archive: tarfile.TarFile
    with tarfile.open(out, 'w:gz', compresslevel=1) as archive:
        archive.add(manifest_path, arcname=RUN_PACK_MANIFEST)
        name: str
        for name in names:
            archive.add(ROOT / name, arcname=name, filter=skip_objects)
    print(f'ci_build.py --cross-pack: {len(names)} inputs of {platform_label} in {out} '
          f'({out.stat().st_size / 2**20:.1f} MiB)', flush=True)


def run_packed(pack: Path, host: str, platform_label: str) -> None:
    """Unpacks a run pack at the workspace and runs what it holds, as a
    native build runs it after its install (the allocator probes, the
    examples' tests, the demonstrators' launch check, the subdirectory
    consumer's probe). The pack must be of this machine's platform and of
    this checkout's revision, and hold every run input."""
    archive: tarfile.TarFile
    with tarfile.open(pack, 'r:gz') as archive:
        archive.extractall(ROOT, filter='tar')
    manifest: dict[str, object] = json.loads((ROOT / RUN_PACK_MANIFEST).read_text(encoding='utf-8'))
    if manifest.get('platform') != platform_label:
        raise SystemExit(f'ci_build.py --run-pack: the pack is {manifest.get("platform")}, this host {platform_label}')
    revision: str = checkout_revision()
    if manifest.get('revision') != revision:
        raise SystemExit(f'ci_build.py --run-pack: the pack is of {manifest.get("revision")}, the checkout {revision}')
    build: Path = ROOT / str(manifest['build'])
    toolkit: Path = ROOT / str(manifest['toolkit'])
    missing: list[str] = [str(path) for path in run_inputs(build, toolkit) if not path.exists()]
    if missing:
        raise SystemExit('ci_build.py --run-pack: the pack lacks ' + ', '.join(missing))
    os.environ['GUI_FORMS_FONT_DIR'] = str(ROOT / 'gui_forms/assets/fonts')
    check_allocator_probes(toolkit, host)
    run_examples(build, toolkit)
    run(build / 'subdirectory-consumer/subdirectory_consumer_probe')
    print(f'ci_build.py --run-pack: {platform_label} ran on this host', flush=True)


def run_gates(toolkit: Path, jobs: int, tidy: bool, stxc: bool) -> None:
    """The source gates over a built tree's compilation database: the CERT
    clang-tidy gate and the analyser (tidy), the STXC passes (stxc)."""
    if tidy:
        check_cert_tidy(toolkit, jobs)
        check_analyzer(toolkit, jobs)
    if stxc:
        check_stxc_passes(toolkit, jobs)


GATES: tuple[str, ...] = ('tidy', 'analyzer', 'stxc')


def gates_only(host: str, build: Path, jobs: int, platform_label: str, gate: str = '',
               shard: tuple[int, int] | None = None, report: Path | None = None) -> None:
    """Runs the source gates (run_gates) over a tree another job built:
    native.yml's source-gate jobs, which unpack the build job's tree without
    its objects at the same path. The gates read only the compilation
    database, the generated headers and ninja's dependency records (a pull
    request's change selection), never an object. With gate (GATES), only
    that gate runs; with shard and report, over shard K of N of its units,
    writing the shard's report (tools/stxc_passes/gate_shards.py) for
    tools/collect_source_gates.py to judge."""
    toolkit: Path = build / 'gui-forms'
    if not (toolkit / 'compile_commands.json').is_file() or not (toolkit / '.ninja_deps').is_file():
        raise SystemExit(f'ci_build.py --gates-only: {toolkit} holds no built tree (compile_commands.json and '
                         '.ninja_deps); unpack the build job\'s tree there first')
    tidy: bool = cert_tidy_wanted(host, False, platform_label)
    stxc: bool = stxc_passes_wanted(host, False, platform_label)
    if not tidy and not stxc:
        raise SystemExit(f'ci_build.py --gates-only: {platform_label} runs no source gate here')
    if not gate:
        run_gates(toolkit, jobs, tidy, stxc)
        return
    sharding: tuple[str, ...] = ()
    if shard is not None and report is not None:
        sharding = ('--shard', f'{shard[0]}/{shard[1]}', '--report', str(report))
    if gate == 'tidy' and tidy:
        check_cert_tidy(toolkit, jobs, sharding)
    elif gate == 'analyzer' and tidy:
        check_analyzer(toolkit, jobs, sharding)
    elif gate == 'stxc' and stxc:
        check_stxc_passes(toolkit, jobs, sharding)
    else:
        raise SystemExit(f'ci_build.py --gates-only: {platform_label} runs no {gate!r} gate here')


def build_toolkit(host: str, build: Path, sdk: Path, jobs: int,
                  sanitize: bool = False, debug_info: str = 'lines', install_only: bool = False,
                  test_cache: Path | None = None, platform_label: str = '', defer_gates: bool = False,
                  compile_shard: tuple[int, int] | None = None, compile_only: bool = False,
                  host_tools: str = '', cross_pack: Path | None = None) -> None:
    """Build the tree, install it into sdk, check the install, and pack the test cache.

    The tree is configured for the test cache (GUI_FORMS_TEST_CACHE, with
    the reference arithmetic: toolkit_options) and built whole. With
    sanitize, it is built in its own directory with the sanitizers
    (debug_info: `lines` or `full`, DEBUG_INFO_FLAGS) and checked borrowed
    views; nothing is installed into sdk, and the cache packed from it is
    the sanitize kind, which gui_forms_tests' sanitizer runs link. Otherwise
    the SDK is installed into sdk and checked (its notices; on Windows its
    DLLs' imports), and the installed reference examples are built against
    it and run: the toolkit's smoke check. install_only stops there (a
    consumer's smoke build at a pin). test_cache, a directory, receives the
    packed cache (tools/test_cache.py pack, as platform_label). defer_gates
    leaves the source gates (run_gates) to another job, which runs them with
    gates_only over this tree; the compilation database is still written.
    compile_shard, (K, N), configures the same tree and then compiles only
    shard K of N of the build-time tools' objects (tools/ci_compile_shard.py)
    into the compiler cache, for native.yml's compile-shards job: nothing is
    linked, installed or packed, and a failed compile raises.
    compile_only builds the whole tree and stops: nothing it built is run,
    installed or packed. It is the cross build's mode (native.yml's
    windows-arm64 cross job, stage (a) of the windows-arm64 study: an x64
    host compiles and links aarch64-pc-windows-msvc and cannot run it).
    host_tools, a list of folders separated by semicolons, is
    GUI_FORMS_HOST_TOOLS_DIR (cmake/HostTools.cmake): where a cross build
    finds the build-time tools of a native build of the same commit.
    cross_pack, a file, is a Linux cross build's mode (linux_cross: the build
    host compiles linux-arm64 for the arm64 test host): everything a native
    build does but run what it built. The SDK is installed and checked, the
    reference examples and the subdirectory consumer are built against it,
    the test cache is packed, and run_inputs go into the run pack, which
    --run-pack runs on the target (run_packed).
    """
    toolkit: Path = build / ('gui-forms-sanitize' if sanitize else 'gui-forms')
    build_record_path(toolkit).unlink(missing_ok=True)
    options: list[str] = []
    miniaudio: Path = toolkit / '_deps/gui_forms_miniaudio-src'
    if (miniaudio / 'miniaudio.h').is_file():
        # Source was restored from the pinned dependency cache. Audio.cmake
        # checks both decoder/header digests before compiling it. A missing
        # FetchContent stamp must not discard and clone these same bytes again.
        options.append(f'-DFETCHCONTENT_SOURCE_DIR_GUI_FORMS_MINIAUDIO={miniaudio}')
    prepare_host(ROOT / 'gui_forms', True)
    options.extend(host_options(host))
    if host == 'linux' and os.environ.get('GITHUB_ACTIONS') == 'true':
        # C-10: the Linux CI image has LLVM's and Clang's development headers
        # (template_harness projects/gui_forms.toml), so effects are verified
        # there; a skipped plugin fails the configure.
        options.append('-DGUI_FORMS_EFFECT_VERIFY_REQUIRED=ON')
    # The stx package (cmake/Stx.cmake): GUI_FORMS_STX_PREFIX links one built
    # elsewhere; GUI_FORMS_STX_PACKAGE_DIR (CI: restored from a cache) is where
    # it is built and reused, with a directory of its own for the sanitized
    # build, whose flags differ.
    stx_package_dir: str = os.environ.get('GUI_FORMS_STX_PACKAGE_DIR', '')
    if stx_package_dir and sanitize:
        stx_package_dir += '-sanitize'
    options.extend(stx_options(os.environ.get('GUI_FORMS_STX_PREFIX', ''), stx_package_dir))
    if host_tools:
        options.append(f'-DGUI_FORMS_HOST_TOOLS_DIR={host_tools}')
    if sanitize:
        sanitizer_cmake: list[str]
        sanitizer_environment: dict[str, str]
        # On Linux these are -DCMAKE_<LANG>_FLAGS values, which replace the
        # toolchain's _INIT flags; cmake/llvm.cmake appends -stdlib=libc++
        # to them, so the sanitized tree builds against libc++ 23 too, and
        # the configure refuses a tree that would not.
        sanitizer_cmake, sanitizer_environment = sanitizer_options(
            host, ROOT / 'gui_forms/tools/sanitizer/lsan.supp', debug_info)
        options.extend(sanitizer_cmake)
        # The sanitizer tree checks borrowed views against their owners
        # (gui_forms/borrow/borrowed_view/borrowed_view.hpp, owner ruling
        # 2026-11-11); the plain tree compiles the plain views.
        options.append('-DGUI_FORMS_CHECKED_BORROWS=ON')
        os.environ.update(sanitizer_environment)
    # The text masks, as build_sdk.py --features all builds them: the
    # tests' SDK-consumer link test (gui_forms_sdk_consumer_link) then links
    # GUIForms::TextMasks from the installed Application archive, which the
    # one-module SDK once shipped without the masks (b68c80ecc, 2d4bb797b)
    # while a tree without them passed.
    options.append('-DGUI_FORMS_BUILD_TEXT_MASKS=ON')
    # The C++20 module (cmake/Module.cmake), on macOS and Linux: the tests'
    # module consumer (gui_forms_tests tests/module_consumer, the test
    # gui_forms_module_consumer) then builds `import gui_forms;` against the
    # installed SDK and runs. Until 1.0.7 no CI tree built the module, so
    # that consumer never ran (STXC audit J5). Windows follows once the
    # module is proven on the two Clang hosts.
    if host in ('macos', 'linux'):
        options.append('-DGUI_FORMS_BUILD_MODULE=ON')
    # No link-time optimisation in the tree the test cache is packed from
    # (owner, 2026-11-17: build times), nor in the SDK and build-<sha> caches
    # consumers link (owner, 2026-11-29: plain machine code;
    # toolkit_configure.toolkit_options passes GUI_FORMS_LTO=OFF). With
    # GUI_FORMS_LTO the archives hold bitcode, and each of the several
    # hundred test programs ran ThinLTO's code generation over the whole
    # toolkit at its link: on the Windows runner about 79 of the build's 112
    # minutes went to linking. GUI_FORMS_CI_LTO=1 turns it on here.
    if os.environ.get('GUI_FORMS_CI_LTO') == '1':
        options.append('-DGUI_FORMS_LTO=ON')
    # Warnings are failures in CI (owner, 2026-11-17).
    options.append('-DGUI_FORMS_WARNINGS_AS_ERRORS=ON')
    # The CERT clang-tidy gate and the STXC passes' clang gates read the
    # compilation database.
    tidy: bool = cert_tidy_wanted(host, sanitize, platform_label)
    stxc: bool = stxc_passes_wanted(host, sanitize, platform_label)
    if tidy or stxc:
        options.append('-DCMAKE_EXPORT_COMPILE_COMMANDS=ON')
    configure: list[str] = [
        'cmake', '-S', str(ROOT / 'gui_forms'), '-B', str(toolkit), '-G', 'Ninja',
        *toolkit_options(ROOT / 'gui_forms', sdk, True), *options]
    configure_tree(toolkit, configure)
    report_stx_package(toolkit, os.environ.get('GUI_FORMS_STX_PACKAGE_RESTORED', '') == 'true')
    if compile_shard is not None:
        status: int = compile_shard_objects(toolkit, compile_shard[0], compile_shard[1], jobs)
        if status != 0:
            raise SystemExit(f'ci_build.py --compile-shard: ninja exited {status}; the objects that compiled '
                             'are in the compiler cache')
        return
    build_logged(toolkit, sanitize, '--parallel', str(jobs))
    write_build_record(toolkit, BUILT_EVERYTHING, 'the whole tree')
    if compile_only:
        print(f'ci_build.py --compile-only: {platform_label} compiled and linked; nothing is run, '
              'installed or packed', flush=True)
        return
    if cross_pack is None:
        check_allocator_probes(toolkit, host)
    if defer_gates and (tidy or stxc):
        print('ci_build.py: the source gates (CERT tidy, analyser, STXC passes) run in their own job '
              '(--gates-only)', flush=True)
    else:
        run_gates(toolkit, jobs, tidy, stxc)
    os.environ['GUI_FORMS_FONT_DIR'] = str(ROOT / 'gui_forms/assets/fonts')
    if not sanitize:
        # Windows: the installed DLLs and programs drop their COFF symbol
        # tables (about a fifth of a Release DLL); a Release build carries
        # no debug information, and nothing reads the symbols at run time.
        install_command: list[str] = ['cmake', '--install', str(toolkit)]
        if host == 'windows':
            install_command.append('--strip')
        run(*install_command)
        check_installed_notices(sdk)
        # No consumer-facing file names this build's trees or loads a plugin
        # from them (gui_forms_tests#12: the cast pass reached the module).
        run(sys.executable, '-B', ROOT / 'gui_forms/tools/check_installed_prefix.py', sdk,
            '--build-dir', toolkit, '--source-dir', ROOT / 'gui_forms')
        if host == 'windows':
            check_windows_sdk_imports(sdk)
        examples: Path = build / 'installed-reference-examples'
        run('cmake', '-S', ROOT / 'gui_forms/examples/reference', '-B', examples,
            '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release', f'-DCMAKE_PREFIX_PATH={sdk}',
            # This interpreter runs the windowed examples' MCP check
            # (tools/check_mcp_launch.py), so the check never skips quietly.
            f'-DPython3_EXECUTABLE={sys.executable}',
            *toolchain_options(ROOT / 'gui_forms'))
        run('cmake', '--build', examples, '--parallel', jobs)
        if cross_pack is None:
            run_examples(build, toolkit)
        check_subdirectory_consumer(host, build, toolkit, jobs, stx_package_dir, run_probe=cross_pack is None)
    if cross_pack is not None:
        write_run_pack(build, toolkit, platform_label, cross_pack)
    if install_only or test_cache is None:
        return
    run(sys.executable, '-B', ROOT / 'gui_forms/tools/test_cache.py', 'pack', '--build-dir', toolkit,
        '--platform', platform_label, '--kind', 'sanitize' if sanitize else 'normal', '--output', test_cache)


def build_high_integrity(host: str, build: Path, jobs: int, clipboard_text: bool,
                         test_cache: Path | None, platform_label: str) -> None:
    """Configures and builds the high-integrity tree (cmake/HighIntegrity.cmake)
    in build/gui-forms-high-integrity, and packs its test cache (the
    high-integrity kind: gui_forms_tests builds its high-integrity tests
    alone against it) into test_cache when given.

    Its own configure: toolkit_options turns on the audio service, which the
    configuration refuses. The warning baseline is not checked: the tree
    compiles a different set of sources. Nothing is installed.
    """
    toolkit: Path = build / 'gui-forms-high-integrity'
    prepare_host(ROOT / 'gui_forms', True)
    stx_package_dir: str = os.environ.get('GUI_FORMS_STX_PACKAGE_DIR', '')
    if stx_package_dir:
        stx_package_dir += '-high-integrity'
    allowance: str = 'ON' if clipboard_text else 'OFF'
    configure: list[str] = [
        'cmake', '-S', str(ROOT / 'gui_forms'), '-B', str(toolkit), '-G', 'Ninja',
        '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_INSTALL_LIBDIR=lib',
        *toolchain_options(ROOT / 'gui_forms'),
        '-DCMAKE_POSITION_INDEPENDENT_CODE=ON', '-DGUI_FORMS_HIGH_INTEGRITY=ON', '-DGUI_FORMS_TEST_CACHE=ON',
        f'-DGUI_FORMS_HIGH_INTEGRITY_ALLOW_CLIPBOARD_TEXT={allowance}',
        *host_options(host),
        *stx_options(os.environ.get('GUI_FORMS_STX_PREFIX', ''), stx_package_dir)]
    configure_tree(toolkit, configure)
    run('cmake', '--build', toolkit, '--parallel', jobs)
    if test_cache is not None:
        run(sys.executable, '-B', ROOT / 'gui_forms/tools/test_cache.py', 'pack', '--build-dir', toolkit,
            '--platform', platform_label, '--kind', 'high-integrity', '--output', test_cache)


def main() -> None:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--jobs', type=int, default=4)
    parser.add_argument('--debug-info', choices=tuple(DEBUG_INFO_FLAGS), default='',
                        help='with --sanitize, the debug information: lines (-gline-tables-only, the default) '
                             'or full (-g); also ' + DEBUG_INFO_VARIABLE)
    parser.add_argument('--sanitize', action='store_true',
                        help='build in gui-forms-sanitize with ASan and UBSan (and LSan on Linux and macOS) '
                             'and pack the sanitize test cache; nothing is installed')
    parser.add_argument('--install-only', action='store_true',
                        help='build, install and check the SDK (with the installed reference examples) and '
                             'pack no test cache: a consumer\'s smoke build at a tested pin')
    parser.add_argument('--test-cache', type=Path,
                        help='pack the test cache (tools/test_cache.py) into this directory')
    parser.add_argument('--high-integrity', action='store_true',
                        help='build the high-integrity tree (cmake/HighIntegrity.cmake) in '
                             'gui-forms-high-integrity')
    parser.add_argument('--allow-clipboard-text', action='store_true',
                        help='with --high-integrity, keep the clipboard text allowance')
    parser.add_argument('--defer-gates', action='store_true',
                        help='leave the source gates (CERT tidy, analyser, STXC passes) to a later '
                             '--gates-only run over this tree')
    parser.add_argument('--gates-only', action='store_true',
                        help='build nothing: run the source gates over the tree a --defer-gates build left '
                             'at the usual path')
    parser.add_argument('--gate', choices=GATES, default='',
                        help='with --gates-only: run only this gate')
    parser.add_argument('--gate-shard', default='',
                        help='with --gate: K/N, check only shard K of N of the gate\'s units')
    parser.add_argument('--gate-report', type=Path, default=None,
                        help='with --gate-shard: write the shard\'s report here (tools/collect_source_gates.py)')
    parser.add_argument('--compile-shard', default='',
                        help='K/N: configure the plain tree as the build job does, then compile only shard K of '
                             'N of the build-time tools\' objects into the compiler cache (tools/ci_compile_shard.py)')
    parser.add_argument('--compile-only', action='store_true',
                        help='build the plain tree whole and stop: run, install and pack nothing (a cross '
                             'build, which cannot run what it builds)')
    parser.add_argument('--cross-pack', type=Path, default=None,
                        help='a Linux cross build (GUI_FORMS_LINUX_TARGET names another target): build, install '
                             'and pack as a native build does, run nothing, and pack what the run reads into this '
                             'file for --run-pack on the target')
    parser.add_argument('--run-pack', type=Path, default=None,
                        help='build nothing: unpack a --cross-pack file at the workspace and run it on this host')
    parser.add_argument('--host-tools', default='',
                        help='GUI_FORMS_HOST_TOOLS_DIR: folders (separated by ;) holding the build-time tools '
                             'of a native build of the same commit (cmake/HostTools.cmake)')
    args: argparse.Namespace = parser.parse_args()
    if args.jobs < 1:
        parser.error('--jobs must be positive')
    if args.install_only and (args.sanitize or args.test_cache):
        parser.error('--install-only builds and installs the plain tree and packs nothing')
    if args.high_integrity and (args.sanitize or args.install_only):
        parser.error('--high-integrity builds its own tree; it takes only --jobs, --test-cache and '
                     '--allow-clipboard-text')
    if args.allow_clipboard_text and not args.high_integrity:
        parser.error('--allow-clipboard-text is an allowance of --high-integrity')
    if args.debug_info and not args.sanitize:
        parser.error('--debug-info applies to the sanitized build only')
    if args.gates_only and (args.sanitize or args.install_only or args.high_integrity or args.test_cache
                            or args.defer_gates):
        parser.error('--gates-only builds nothing; it takes only --jobs and the --gate options')
    gate_shard: tuple[int, int] | None = None
    if args.gate and not args.gates_only:
        parser.error('--gate chooses among the gates of --gates-only')
    if (args.gate_shard or args.gate_report) and not (args.gate and args.gate_shard and args.gate_report):
        parser.error('--gate-shard and --gate-report go together, with --gate')
    if args.gate_shard:
        try:
            gate_shard = parse_shard(args.gate_shard)
        except ValueError as error:
            parser.error(str(error))
    if args.defer_gates and (args.sanitize or args.high_integrity):
        parser.error('--defer-gates applies to the plain tree, the only one the source gates read')
    compile_shard: tuple[int, int] | None = None
    if args.compile_shard:
        if (args.sanitize or args.install_only or args.high_integrity or args.test_cache or args.defer_gates
                or args.gates_only):
            parser.error('--compile-shard compiles part of the plain tree and packs nothing; it takes only --jobs')
        try:
            compile_shard = parse_shard(args.compile_shard)
        except ValueError as error:
            parser.error(str(error))
    if args.compile_only and (args.sanitize or args.install_only or args.high_integrity or args.test_cache
                              or args.gates_only or args.compile_shard):
        parser.error('--compile-only builds the plain tree and packs nothing; it takes --jobs, --defer-gates '
                     'and --host-tools')
    if args.cross_pack and (args.sanitize or args.install_only or args.high_integrity or args.gates_only
                            or args.compile_shard or args.compile_only or args.run_pack):
        parser.error('--cross-pack builds and packs the plain tree; it takes --jobs, --test-cache, --defer-gates '
                     'and --host-tools')
    if args.cross_pack and not linux_cross():
        parser.error('--cross-pack is for a Linux build whose GUI_FORMS_LINUX_TARGET is not this machine')
    if args.run_pack and (args.sanitize or args.install_only or args.high_integrity or args.gates_only
                          or args.compile_shard or args.compile_only or args.test_cache or args.defer_gates
                          or args.host_tools):
        parser.error('--run-pack builds nothing; it takes the pack alone')
    if args.host_tools and (args.high_integrity or args.gates_only):
        parser.error('--host-tools applies to a build of the plain or sanitized tree')
    debug_info: str = 'lines'
    try:
        debug_info = debug_info_mode(args.debug_info, dict(os.environ))
    except ValueError as error:
        parser.error(str(error))
    hosts: dict[str, str] = {'Darwin': 'macos', 'Linux': 'linux', 'Windows': 'windows'}
    host: str = hosts[platform.system()]
    # On Windows the label is the target's (windows-x64 or windows-arm64), never the emulated machine's.
    platform_label: str = host_label()
    test_cache: Path | None = args.test_cache.resolve() if args.test_cache else None
    # The build root by its real path: with ccache's base_dir set, depfiles are
    # written relative to the compiler's real working directory, so a build
    # tree reached through a symlink records generated headers under paths
    # ninja does not match to their generating rule (form_shared_source).
    build_root: Path = ROOT / '.build'
    build_root.mkdir(parents=True, exist_ok=True)
    build: Path = build_root.resolve() / ('native-' + platform_label)
    build.mkdir(parents=True, exist_ok=True)
    if args.run_pack:
        run_packed(args.run_pack.resolve(), host, platform_label)
        return
    if args.high_integrity:
        build_high_integrity(host, build, args.jobs, args.allow_clipboard_text, test_cache, platform_label)
        return
    if args.gates_only:
        gates_only(host, build, args.jobs, platform_label, args.gate, gate_shard,
                   args.gate_report.resolve() if args.gate_report else None)
        return
    build_toolkit(host, build, build / 'gui-forms-sdk', args.jobs,
                  args.sanitize, debug_info, args.install_only,
                  test_cache, platform_label, args.defer_gates, compile_shard,
                  args.compile_only, args.host_tools,
                  args.cross_pack.resolve() if args.cross_pack else None)


if __name__ == '__main__':
    main()
