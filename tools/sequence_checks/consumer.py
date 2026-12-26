"""Pack an isolated M4 build and run the selected headless consumer tests."""

import argparse
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys


CASES = re.compile(
    r'splash_baker_tests|hosted_content_tests|skia_splash_bake_tests|'
    r'dock_site|stock_icons|business_card|lcd_|light_map|engine_light|band_|window_band|'
    r'plot_series|vector_drawing|drawing_replay|anatomy|task_dialog|automation_help|'
    r'borrowed_view|frame_corpus|plot_scale|theme_compiler|stock_anatom|shader|'
    r'allocation_statistics|blur|binding_number|audio_tests|dock_layout_tests|menu_controls_tests|'
    r'plot_primitives_tests|page_strip_tests|navigation_pane_tests|tree_list_view_tests|'
    r'automation_core_tests|layout_style_tests|data_grid_view_cells_tests|markdown_tests|text_store_tests|'
    r'xml_tests|json_reader_tests|theme_selector_tests|theme_material_css_tests|form_editor_tests'
)


def headers(root: Path) -> dict[Path, bytes]:
    """Packed files have epoch timestamps, so compare contents across extractions."""
    return {path: hashlib.sha256(path.read_bytes()).digest()
            for path in root.rglob('*') if path.suffix in {'.h', '.hpp', '.inc', '.hxx'}
            and path.is_file() and not path.is_symlink()}


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('baseline', type=Path)
    parser.add_argument('workspace', type=Path)
    parser.add_argument('--relink', action='store_true',
                        help='Refresh only implementation sources and static libraries in a private local cache')
    parser.add_argument('--full', action='store_true',
                        help='Pack a fresh cache and build and run every registered consumer')
    args = parser.parse_args()
    if args.full and args.relink:
        parser.error('A full run needs a fresh cache')
    base = args.baseline.resolve()
    workspace = args.workspace.resolve()
    build = workspace / 'build'
    baseline = base.parents[2]
    source = Path.cwd()
    if (workspace / 'gui_forms').resolve() != source or build.resolve() == base:
        sys.exit('Run rebuild.py in a separate workspace first')
    compiler = next(line.split('=', 1)[1] for line in (base / 'CMakeCache.txt').read_text().splitlines()
                    if line.startswith('CMAKE_CXX_COMPILER:'))
    os.environ['PATH'] = str(Path(compiler).parent) + ':/opt/homebrew/bin:' + os.environ['PATH']
    os.environ['HARNESS_TOOLCHAIN_CACHE'] = str(baseline / '.toolchain')
    os.environ['GUI_FORMS_LLVM_RUNTIME'] = str(baseline / '.build/toolchain/llvm-23.1.7-macos14')
    os.environ['HARNESS_LLVM_RUNTIME'] = os.environ['GUI_FORMS_LLVM_RUNTIME']
    os.environ['HARNESS_WORKSPACE'] = str(workspace)
    os.environ['HARNESS_PROJECT'] = str(workspace / 'template_harness/projects/gui_forms.toml')

    def run(label: str, command: list[str], **options) -> None:
        path = workspace / (label + '.log')
        print(label, path, flush=True)
        with path.open('w') as output:
            result = subprocess.run(command, stdout=output, stderr=subprocess.STDOUT, **options)
        if result.returncode:
            print(path.read_text()[-2500:])
            sys.exit(result.returncode)
        print(path.read_text()[-350:], flush=True)

    if not args.relink:
        # m4build excludes .git. Give the packer an independent index at the
        # baseline revision so it can report the dirty mirror and include new files.
        metadata = workspace / 'source-metadata'
        if not metadata.exists():
            run('metadata', ['git', 'clone', '--shared', '--no-checkout', str(baseline / 'gui_forms'), str(metadata)])
        env = os.environ.copy()
        env.update(GIT_DIR=str(metadata / '.git'), GIT_WORK_TREE=str(source),
                   GIT_INDEX_FILE=str(workspace / 'source.index'))
        run('index', ['git', 'read-tree', 'HEAD'], env=env)
        run('pack', [sys.executable, '-B', 'tools/test_cache.py', 'pack', '--build-dir', str(build),
                     '--platform', 'macos-arm64', '--kind', 'sanitize', '--output', str(workspace / 'cache')], env=env)
    tests = workspace / 'gui_forms_tests'
    if not tests.exists():
        run('tests-source', ['git', 'clone', '--shared', str(baseline / 'gui_forms_tests'), str(tests)])
    os.chdir(tests)
    sys.path.insert(0, str(tests / 'tools'))
    import ci_tests as ci

    cache_root = tests / '.cache/test-cache'
    if args.relink:
        # Developer iteration only. The original archive stays untouched.
        # Changing the SDK, build configuration or pinned libraries requires
        # a fresh pack. Only static consumers are selected below.
        cache = cache_root / 'local-macos-arm64-sanitize'
        if not (cache / 'manifest.json').is_file() or not cache.resolve().is_relative_to(workspace):
            sys.exit('Pack the private cache before relinking')
        if headers(source / 'include') != {source / path.relative_to(cache / 'source'): digest
                                           for path, digest in headers(cache / 'source/include').items()}:
            sys.exit('Public header changes require a fresh cache')
        run('refresh-source', ['rsync', '-rc', str(source / 'src') + '/', str(cache / 'source/src') + '/'])
        for library in (cache / 'build').glob('libgui_forms*.a'):
            rebuilt = build / library.name
            if library.is_symlink() or not rebuilt.is_file():
                sys.exit('Unexpected cache library ' + str(library))
            shutil.copyfile(rebuilt, library)
    else:
        archive, = (workspace / 'cache').glob('*.tar.gz')
        prior = headers(cache_root / 'local-macos-arm64-sanitize')
        cache = ci.fetch_test_cache.fetch(ci.fetch_test_cache.Lock(ci.fetch_test_cache.LOCK),
                                          'macos-arm64', 'sanitize', cache_root, archive, True)
        ci.place_harness(cache)
        # Force relinking even when the archive resets a changed library's mtime.
        for path, digest in headers(cache).items():
            if digest != prior.get(path):
                path.touch()
        for path in (cache / 'build').rglob('*'):
            if path.suffix in {'.a', '.dylib', '.o'} and path.is_file() and not path.is_symlink():
                path.touch()

    # CMake records the symlink spelling of this mirror. Select the in-tree
    # toolchain so it can resolve its companions. Normalize exported paths so
    # pragma once sees one private header even when a test includes it directly.
    toolchain = cache / 'source/cmake/llvm.cmake'
    exports = cache / 'GUIFormsTestCache.cmake'
    original = exports.read_text()
    normalized = original.replace(str(workspace / 'gui_forms') + '/', str(cache / 'source') + '/')
    if original != normalized:
        exports.write_text(normalized)
    testbuild = workspace / 'test-native'
    ci.write_file_api_query(testbuild)
    run('test-configure', ['cmake', '-S', str(tests), '-B', str(testbuild), '-G', 'Ninja',
                           '-C', str(ci.local_settings(cache, testbuild)), '-DCMAKE_TOOLCHAIN_FILE=' + str(toolchain),
                           '-DGUI_FORMS_TEST_CACHE=' + str(cache)])
    difference = ci.check_linker(cache, testbuild)
    if difference:
        sys.exit(difference)
    if args.full:
        run('full-build', ['cmake', '--build', str(testbuild), '--parallel', '5', '--', '-k', '0'])
        run('full-tests', ['ctest', '--test-dir', str(testbuild), '--no-tests=error',
                           '--output-on-failure', '--parallel', '3', '--timeout', '180',
                           '--output-junit', str(workspace / 'full-tests.xml')])
        return
    targets = subprocess.check_output(['ninja', '-C', str(testbuild), '-t', 'targets', 'all'], text=True)
    names = [line.split(':')[0] for line in targets.splitlines()
             if re.match(r'^gui_forms_\w+_tests: .*EXECUTABLE_LINKER', line)]
    selected = [name for name in names if CASES.search(name)]
    if not selected:
        sys.exit('No test executables matched')
    print('Selected', selected, flush=True)
    run('test-build-output', ['cmake', '--build', str(testbuild), '-j', '3', '--target', *selected, '--', '-k', '0'])
    # Selection is process-wide. Run each consumer from a fresh process
    # on each path and keep separate diagnostics for the two runs.
    for path in ('autovectorized', 'intrinsics'):
        environment = dict(os.environ, STX_SIMD_PATH=path)
        run('test-output-' + path, ['ctest', '--test-dir', str(testbuild), '-R',
                                    '^(' + '|'.join(selected) + '|gui_forms_borrowed_view_.*)$',
                                    '--no-tests=error', '--output-on-failure', '-j', '3', '--timeout', '180'],
            env=environment)


if __name__ == '__main__':
    main()
