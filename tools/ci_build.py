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
import re
import shutil
import subprocess
import sys
import time

import harness_link  # noqa: F401  (puts the harness's tools on sys.path)
from ci_compile_shard import compile_shard as compile_shard_objects
from ci_compile_shard import parse_shard
from ci_build_steps import (BUILT_EVERYTHING, BUILT_NOTHING, BUILT_SELECTED, DEBUG_INFO_FLAGS,  # noqa: F401
                            DEBUG_INFO_VARIABLE, SANITIZER_FLAGS, SANITIZER_LINK_FLAGS, build_record_path,
                            configure_tree, debug_info_mode, run, sanitizer_options, write_build_record)
from toolkit_configure import (FEATURE_OPTIONS, HOST_OPTION_NAMES, host_label, host_name,  # noqa: F401
                               host_options, macos_target, prepare_host, stx_options,
                               toolchain_options, toolkit_options)

ROOT: Path = Path(__file__).resolve().parents[2]


def check_windows_sdk_imports(sdk: Path) -> None:
    """Fail when a DLL or program under `sdk` imports a compiler runtime DLL.

    Every Windows binary links libc++ and STXlib's runtime statically
    (cmake/llvm-windows-msvc-own.cmake), so a DLL or program imports
    Windows system DLLs and GUI.Forms' own DLLs only, no C runtime DLL
    (STXlib's C library is linked in); the forbidden names (Microsoft, GCC
    and LLVM runtimes, ucrtbase and the api-ms-win-crt forwarders) are
    package_notices.py's. CMake's and meson's own probes (CMakeFiles,
    meson-private: compiler checks linked with the tools' defaults, never
    shipped) are not looked at. Prints each image's non-system imports. A
    program that consumes GUI.Forms points own_runtime.py evidence --dlls
    at its build tree to check its programs the same way.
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


def check_application_identity(host: str, examples: Path) -> None:
    """The packaging check of GUI.Forms application identity (cmake/GUIFormsApplicationIdentity.cmake).

    The installed reference example identity_probe declares an identity
    through the installed SDK. On Windows its image must carry the ICON
    group 1, VERSIONINFO and the manifest (llvm-readobj --coff-resources);
    on macOS its bundle's Info.plist must name an .icns its Resources hold;
    on Linux its install must hold the .desktop file and the hicolor sizes.
    """
    checker: Path = ROOT / 'gui_forms/tools/check_application_identity.py'
    identifier: str = 'dev.guiforms.reference.identityprobe'
    if host == 'windows':
        readobj: str = shutil.which('llvm-readobj') or ''
        clang: str = shutil.which('clang') or ''
        if not readobj and clang:
            beside: Path = Path(clang).parent / 'llvm-readobj.exe'
            readobj = str(beside) if beside.is_file() else ''
        if not readobj:
            raise SystemExit('ci_build.py: no llvm-readobj for the application identity check')
        run(sys.executable, '-B', checker, 'windows', examples / 'identity_probe.exe', '--readobj', readobj)
    elif host == 'macos':
        run(sys.executable, '-B', checker, 'macos', examples / 'identity_probe.app', '--id', identifier)
    else:
        prefix: Path = examples.parent / 'installed-reference-examples-prefix'
        run('cmake', '--install', examples, '--prefix', prefix)
        run(sys.executable, '-B', checker, 'linux', prefix, '--id', identifier)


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


# The allocator probes as a FreeBSD test host's job (--testhost-job): STXlib's run list
# (runtime/testhost/run_list.h, the format template_harness runner/freebsd-pi/run_list.py writes),
# which stxtest runs on the host after run-job.sh copies the job there.
TESTHOST_PROBE_TIMEOUT_SECONDS: int = 30


def write_testhost_job(toolkit: Path, job: Path) -> None:
    """Writes job/run.tsv and a copy of the allocator probes (check_allocator_probes, which a cross
    build cannot run here) at their paths under the toolkit tree."""
    lines: list[str] = ['stxtest-run\t1', 'env\tGF_TEST_HOST=freebsd']
    name: str
    for name in ('gui_forms_allocator_probe', 'gui_forms_allocator_probe_control'):
        program: Path = toolkit / name
        if not program.is_file():
            raise SystemExit(f'ci_build.py --testhost-job: the build has no {program}')
        destination: Path = job / name
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(program, destination)
        lines.append('\t'.join(('test', name, str(TESTHOST_PROBE_TIMEOUT_SECONDS), '.', name)))
    (job / 'run.tsv').write_text('\n'.join(lines) + '\n', encoding='ascii')
    print(f'ci_build.py --testhost-job: {len(lines) - 2} probes in {job}', flush=True)


# A macOS cross build's Mac job (--testhost-job with GUI_FORMS_MACOS_TARGET; tools/macos_cross.py):
# job.json, the steps a hosted Mac runs over what the Linux build host built, and pack.txt, what of the
# workspace macos_cross.py pack carries there. Paths are the fixed root's (macos_cross.ROOT_LINK), which
# names the workspace on both machines.
MAC_JOB_PYTHON: str = 'python3'


def on_mac(path: Path) -> str:
    """path, under the workspace, as the Mac job names it: under the fixed root."""
    from macos_cross import ROOT_LINK
    return (ROOT_LINK / Path(path).resolve().relative_to(ROOT.resolve())).as_posix()


def bundle_of(path: Path) -> Path:
    """The outermost .app bundle holding path, else path: a program in a bundle runs with its Resources."""
    parent: Path
    for parent in reversed(path.parents):
        if parent.suffix == '.app':
            return parent
    return path


def write_mac_job(job: Path, build: Path, toolkit: Path, sdk: Path, examples: Path, consumer_probe: Path,
                  gate: Path | None = None) -> None:
    """Writes job/job.json and job/pack.txt for the Mac that runs this cross build (macos_cross.py run).

    The steps are those a native macOS build runs after its install (build_toolkit): the allocator
    probes, the installed reference examples' CTest, the gate tier's CTest (gate, when given), the
    application identity, every demonstrator's
    MCP launch, the subdirectory consumer's probe, and the binary minimums of the SDK and the examples
    (template_harness harness/audit_macos_minimum.py, which reads them with otool). Nothing in it
    compiles."""
    steps: list[dict[str, object]] = []
    packed: list[Path] = [sdk, examples, consumer_probe]
    if gate is not None:
        packed.append(gate)
    name: str
    for name in ('gui_forms_allocator_probe', 'gui_forms_allocator_probe_control'):
        program: Path = toolkit / name
        if not program.is_file():
            raise SystemExit(f'ci_build.py --testhost-job: the build has no {program}')
        steps.append({'name': name, 'argv': [on_mac(program)]})
        packed.append(program)
    steps.append({'name': 'installed reference examples',
                  'argv': ['ctest', '--test-dir', on_mac(examples), '--output-on-failure']})
    if gate is not None:
        steps.append({'name': 'gate tier',
                      'argv': ['ctest', '--test-dir', on_mac(gate), '--output-on-failure']})
    steps.append({'name': 'application identity',
                  'argv': [MAC_JOB_PYTHON, '-B', on_mac(ROOT / 'gui_forms/tools/check_application_identity.py'),
                           'macos', on_mac(examples / 'identity_probe.app'),
                           '--id', 'dev.guiforms.reference.identityprobe']})
    demonstrators: Path = toolkit / 'demonstrators.txt'
    if demonstrators.is_file():
        programs: list[Path] = [Path(line) for line in demonstrators.read_text(encoding='utf-8').splitlines() if line]
        if programs:
            steps.append({'name': 'demonstrators serve MCP',
                          'argv': [MAC_JOB_PYTHON, '-B', on_mac(ROOT / 'gui_forms/tools/check_mcp_launch.py'),
                                   '--require-library-allocator', *[on_mac(program) for program in programs]]})
            packed.extend(programs)
    steps.append({'name': 'subdirectory consumer', 'argv': [on_mac(consumer_probe)]})
    steps.append({'name': 'macOS binary minimums',
                  'argv': [MAC_JOB_PYTHON, '-B', on_mac(ROOT / 'template_harness/harness/audit_macos_minimum.py'),
                           on_mac(sdk), on_mac(examples)]})
    job.mkdir(parents=True, exist_ok=True)
    (job / 'job.json').write_text(json.dumps({'schema': 1, 'platform': host_label(), 'steps': steps}, indent=1)
                                  + '\n', encoding='utf-8')
    relative: list[str] = sorted({bundle_of(Path(path)).resolve().relative_to(ROOT.resolve()).as_posix()
                                  for path in packed})
    (job / 'pack.txt').write_text('\n'.join(relative) + '\n', encoding='utf-8')
    print(f'ci_build.py --testhost-job: {len(steps)} steps for the Mac in {job}', flush=True)


def build_installed_project_cross(build: Path, sdk: Path, jobs: int, host_tools: str, source: Path,
                                  tree_name: str) -> Path:
    """A project of a macOS cross build built against the installed SDK (source, into build/tree_name),
    configured through the fixed root so its CTest file names paths the Mac has (STXMAC_FIND_ROOTS:
    the toolchain file finds packages only under the roots it is given). Its forms are generated by
    the native build-time tools host_tools names (GUI_FORMS_HOST_TOOLS_DIR), since a cross build cannot
    run the form compiler it compiles. The returned tree is the real one."""
    from macos_cross import PYTHON_LINK
    examples: Path = build / tree_name
    mac_sdk: str = on_mac(sdk)
    run('cmake', '-S', on_mac(source), '-B', on_mac(examples),
        '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release', f'-DCMAKE_PREFIX_PATH={mac_sdk}',
        f'-DSTXMAC_FIND_ROOTS={mac_sdk}',
        # The link names this interpreter here and the Mac's there (macos_cross.py link).
        f'-DPython3_EXECUTABLE={PYTHON_LINK.as_posix()}',
        *toolchain_options(ROOT / 'gui_forms'),
        *([f'-DGUI_FORMS_HOST_TOOLS_DIR={host_tools}'] if host_tools else []))
    run('cmake', '--build', on_mac(examples), '--parallel', jobs)
    return examples


def build_installed_examples_cross(build: Path, sdk: Path, jobs: int, host_tools: str) -> Path:
    """The installed reference examples of a macOS cross build (build_installed_project_cross)."""
    examples: Path = build_installed_project_cross(build, sdk, jobs, host_tools, ROOT / 'gui_forms/examples/reference',
                                                   'installed-reference-examples')
    return examples


def build_gate_cross(build: Path, sdk: Path, jobs: int, host_tools: str) -> Path:
    """The gate tier (gate/) of a macOS cross build, built as the examples are; the Mac runs its CTest."""
    gate: Path = build_installed_project_cross(build, sdk, jobs, host_tools, ROOT / 'gui_forms/gate', 'installed-gate')
    return gate


def build_gate(build: Path, sdk: Path, jobs: int) -> None:
    """Builds the gate tier (gate/, GUI.Forms' class tests with negative controls) against the
    installed SDK, as the reference examples are, and runs its CTest: a commit whose gate fails
    stops here, before gui_forms_tests or anything else pins it."""
    gate: Path = build / 'installed-gate'
    run('cmake', '-S', ROOT / 'gui_forms/gate', '-B', gate, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
        f'-DCMAKE_PREFIX_PATH={sdk}', *toolchain_options(ROOT / 'gui_forms'))
    run('cmake', '--build', gate, '--parallel', jobs)
    run('ctest', '--test-dir', gate, '--output-on-failure')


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
                                run_probe: bool = True, host_tools: str = '') -> Path:
    """Builds tools/subdirectory_consumer, a project that adds GUI.Forms with
    add_subdirectory and opts its program into the library allocator, and
    runs that program, the allocator probe, which fails unless the
    replacement is live. Only the probe and what it links are built. It links
    the stx package the toolkit's build made or linked (GUI_FORMS_STX_PREFIX:
    as is, never rebuilt), with the same package choices (skia, and vorbis
    through the audio service's stx decoder). run_probe False (a cross build) builds the probe and
    leaves its run to the target machine; the probe's path is returned."""
    stx_prefix: str = os.environ.get('GUI_FORMS_STX_PREFIX', '') or stx_package_dir or str(toolkit / 'stx-package')
    consumer: Path = build / 'subdirectory-consumer'
    run('cmake', '-S', ROOT / 'gui_forms/tools/subdirectory_consumer', '-B', consumer, '-G', 'Ninja',
        '-DCMAKE_BUILD_TYPE=Release', *toolchain_options(ROOT / 'gui_forms'),
        '-DGUI_FORMS_SOURCE_DIR=' + (ROOT / 'gui_forms').resolve().as_posix(),
        '-DGUI_FORMS_BUILD_AUDIO=ON',
        # The probe needs neither; leaving them out keeps the second
        # configure short.
        '-DGUI_FORMS_LOCALIZABLE_PLUGIN=OFF', '-DGUI_FORMS_BUILD_GALLERY_MODEL=OFF',
        *host_options(host), *stx_options(stx_prefix, ''),
        *([f'-DGUI_FORMS_HOST_TOOLS_DIR={host_tools}'] if host_tools else []))
    run('cmake', '--build', consumer, '--parallel', str(jobs), '--target', 'subdirectory_consumer_probe')
    suffix: str = '.exe' if host == 'windows' else ''
    probe: Path = consumer / ('subdirectory_consumer_probe' + suffix)
    if run_probe:
        run(probe)
    return probe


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
                  host_tools: str = '', testhost_job: Path | None = None) -> None:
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
    """
    toolkit: Path = build / ('gui-forms-sanitize' if sanitize else 'gui-forms')
    build_record_path(toolkit).unlink(missing_ok=True)
    options: list[str] = []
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
    # Every optional component, as build_sdk.py --features all builds them
    # (toolkit_configure.FEATURE_OPTIONS: the text masks and the audio loop
    # transport), on every platform: this tree's install is the build-<sha>
    # SDK every application links, so it carries each component a consumer
    # may request (tools/sdk_components.py checks it before it is
    # published). The tests' SDK-consumer link test
    # (gui_forms_sdk_consumer_link) links GUIForms::TextMasks from the
    # installed Application archive, which the one-module SDK once shipped
    # without the masks (b68c80ecc, 2d4bb797b) while a tree without them
    # passed.
    options.extend(FEATURE_OPTIONS)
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
    if compile_only and macos_target():
        # The Linux build host's macOS build (owner ruling, 2026-12-23): it installs and checks the SDK
        # and builds everything a native macOS build runs after its install; the Mac runs it from
        # the job (write_mac_job).
        print(f'ci_build.py --compile-only: {platform_label} compiled and linked; the Mac runs it', flush=True)
        if defer_gates and (tidy or stxc):
            print('ci_build.py: the source gates run in their own job (--gates-only)', flush=True)
        os.environ['GUI_FORMS_FONT_DIR'] = str(ROOT / 'gui_forms/assets/fonts')
        run('cmake', '--install', str(toolkit))
        check_installed_notices(sdk)
        run(sys.executable, '-B', ROOT / 'gui_forms/tools/check_installed_prefix.py', sdk,
            '--build-dir', toolkit, '--source-dir', ROOT / 'gui_forms')
        cross_examples: Path = build_installed_examples_cross(build, sdk, jobs, host_tools)
        cross_gate: Path = build_gate_cross(build, sdk, jobs, host_tools)
        probe: Path = check_subdirectory_consumer(host, build, toolkit, jobs, stx_package_dir, run_probe=False,
                                                  host_tools=host_tools)
        if testhost_job is not None:
            write_mac_job(testhost_job, build, toolkit, sdk, cross_examples, probe, cross_gate)
        if test_cache is not None:
            run(sys.executable, '-B', ROOT / 'gui_forms/tools/test_cache.py', 'pack', '--build-dir', toolkit,
                '--platform', platform_label, '--kind', 'normal', '--output', test_cache)
        return
    if compile_only:
        print(f'ci_build.py --compile-only: {platform_label} compiled and linked; nothing is run, '
              'installed or packed', flush=True)
        if testhost_job is not None:
            write_testhost_job(toolkit, testhost_job)
        if test_cache is not None:
            # A FreeBSD build's test cache (main checks it is one), for gui_forms_tests' FreeBSD
            # jobs, which build the suite against it here and run it on the test host.
            run(sys.executable, '-B', ROOT / 'gui_forms/tools/test_cache.py', 'pack', '--build-dir', toolkit,
                '--platform', platform_label, '--kind', 'normal', '--output', test_cache)
        return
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
        run('ctest', '--test-dir', examples, '--output-on-failure')
        check_application_identity(host, examples)
        build_gate(build, sdk, jobs)
        # Every demonstrator serves --mcp-fcfs (tools/check_mcp_launch.py; CMake
        # lists them in demonstrators.txt when the automation is built).
        demonstrators: Path = toolkit / 'demonstrators.txt'
        if demonstrators.is_file():
            programs: list[str] = [line for line in demonstrators.read_text(encoding='utf-8').splitlines() if line]
            if programs:
                # Each one opts into the library allocator (CMakeLists.txt), and
                # the check fails a program whose opt-in is not live.
                run(sys.executable, '-B', ROOT / 'gui_forms/tools/check_mcp_launch.py',
                    '--require-library-allocator', *programs)
        check_subdirectory_consumer(host, build, toolkit, jobs, stx_package_dir)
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
    parser.add_argument('--testhost-job', type=Path, default=None,
                        help='with --compile-only, for FreeBSD (GUI_FORMS_FREEBSD_TARGET): write the allocator '
                             'probes as a FreeBSD test host\'s job in this folder (template_harness '
                             'runner/freebsd-pi/run-job.sh runs it); for macOS from Linux '
                             '(GUI_FORMS_MACOS_TARGET): write the Mac\'s job and pack list (tools/macos_cross.py run)')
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
    cross_target: bool = host_name().startswith('freebsd') or bool(macos_target())
    if args.compile_only and args.test_cache and not cross_target:
        parser.error('--compile-only packs a test cache only for a FreeBSD or macOS cross build '
                     '(GUI_FORMS_FREEBSD_TARGET, GUI_FORMS_MACOS_TARGET)')
    if args.compile_only and (args.sanitize or args.install_only or args.high_integrity
                              or args.gates_only or args.compile_shard):
        parser.error('--compile-only builds the plain tree and packs nothing; it takes --jobs, --defer-gates '
                     'and --host-tools')
    if args.host_tools and (args.high_integrity or args.gates_only):
        parser.error('--host-tools applies to a build of the plain or sanitized tree')
    debug_info: str = 'lines'
    try:
        debug_info = debug_info_mode(args.debug_info, dict(os.environ))
    except ValueError as error:
        parser.error(str(error))
    # freebsd when GUI_FORMS_FREEBSD_TARGET names a target (toolkit_configure.freebsd_target).
    host: str = host_name()
    if host == 'freebsd' and not args.compile_only:
        parser.error('a FreeBSD build is a cross build: it takes --compile-only (and --testhost-job), and the '
                     'FreeBSD test host runs what it built')
    if macos_target() and not args.compile_only:
        parser.error('a macOS build from Linux is a cross build: it takes --compile-only (and --testhost-job), '
                     'and a Mac runs what it built (tools/macos_cross.py run)')
    if args.testhost_job and not cross_target:
        parser.error('--testhost-job writes a cross build\'s job; set GUI_FORMS_FREEBSD_TARGET or '
                     'GUI_FORMS_MACOS_TARGET')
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
                  args.testhost_job.resolve() if args.testhost_job else None)


if __name__ == '__main__':
    main()
