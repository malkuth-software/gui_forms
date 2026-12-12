"""Isolated SVG and player checks. Run in the M4 mirror with the host audit compile database."""
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import shlex
import subprocess
import sys

root = Path.cwd()
work, svg = (Path(arg).resolve() for arg in sys.argv[1:3])
out = root / '.build/svg-check'
out.mkdir(exist_ok=True, parents=True)
units = json.loads((root / '.build/host-audit/all.json').read_text())
base, = [u for u in units if u['file'].endswith('/resources/vector_drawing/vector_drawing.cpp')]
build = work / 'test-native'
ninja = '/opt/homebrew/bin/ninja'
def compile_one(source):
    obj = out / (source.name + '.o')
    args = shlex.split(base['command'])
    args = args[:args.index('-MD')]
    args[1:1] = ['-I' + str(svg / 'include'), '-I' + str(root / 'include')]
    if 'replay' in sys.argv:
        args[1:1] = ['-iquote', str(Path(base['file']).parent)]
    if 'bench' in sys.argv or 'replay' in sys.argv:
        args = [s for s in args if not s.startswith(('-fsanitize', '-fno-sanitize')) and s != '-O2']
        args.insert(1,'-O3')
    if source.name == 'svg_read_fuzz.cpp':
        args.insert(1, '-DSTX_SVG_FUZZ_STANDALONE=1')
    if source.is_relative_to(svg):
        args = [s for s in args if not s.startswith('-fplugin')]
    subprocess.run(args + ['-c', str(source), '-o', str(obj)], cwd=base['directory'], check=True)
    return str(obj)

def commands(target):
    return subprocess.check_output([ninja,'-t','commands','gui_forms_' + target],cwd=build,text=True).splitlines()

def run(name, sources, test=None):
    lines = commands(test or 'animation_tests')
    runner = 'test_launcher.c.o' in lines[-1]
    link = shlex.split(lines[-3 if runner else -1].split(' && ')[1])
    if not test:
        assert not runner
        obj = next(s for s in link if s.endswith('.cpp.o'))
        link.remove(obj)
    link = [s for s in link if Path(s).name != 'libstx_svg.a']
    exe = out / name
    link[link.index('-o')+1] = str(exe)
    subprocess.run(link[:1]+sources+link[1:],cwd=build,check=True)
    print(name, flush=True)
    argv = [exe]
    if runner:
        argv.append('gui_forms_' + test)
    elif name == 'player':
        argv.extend([root/'assets/fonts/Carlito-Regular.ttf',root/'tools/host_audit/trail.svg',out])
    elif name == 'icons':
        argv.extend(['--source',root/'assets/icons/heroicons','--output',out/'icons.inc'])
    subprocess.run(argv,cwd=build,check=True,timeout=120)

if 'bench' in sys.argv:
    current = svg
    for svg in [Path('/Volumes/Storage/gui_forms_integration/san-399797694/.build/native-macos-arm64/gui-forms-sanitize/_deps/gui_forms_stx-src/stx_svg'), current]:
        print(svg, flush=True)
        with ThreadPoolExecutor(5) as pool:
            files = sorted((svg / 'src').glob('*.cpp')) + [root/'tools/host_audit/svg_cost.cpp']
            run('bench', list(pool.map(compile_one,files)))
    sys.exit(0)
with ThreadPoolExecutor(5) as pool:
    objects = list(pool.map(compile_one, sorted((svg / 'src').glob('*.cpp'))))
    run('reader',objects + [compile_one(svg / 'tests/svg_reader_tests.cpp')])
    run('reader-fuzz',objects + [compile_one(svg / 'fuzz/svg_read_fuzz.cpp')])
    if 'icons' in sys.argv:
        # Same inventory, same pack. Compare all output bytes, not just counts.
        import hashlib
        source = root / 'assets/icons/heroicons'
        result = out / 'icons.inc'
        run('icons', objects + [compile_one(root/'tools/stock_icon_generator/stock_icon_generator.cpp')])
        expected = (work / 'build/generated/stock_icons/stock_icon_data.inc').read_bytes()
        if result.read_bytes() != expected:
            raise RuntimeError('Stock icon pack changed')
        print(len(list(source.rglob('*.svg'))), 'files', hashlib.sha256(expected).hexdigest(), flush=True)
    if 'reader' not in sys.argv:
        player = Path(base['file'])
        objects.extend(pool.map(compile_one, [player.with_name('vector_raster.cpp'),
                                             root/'src/core/resources/fonts/bundled_font_set.cpp']))
        probe = compile_one(Path(__file__).with_suffix('.cpp'))
        if 'replay' in sys.argv:
            # Same imported drawing and compiler. Restore just the former
            # full path walks on fill and stroke in an isolated source.
            old = out / 'uncached.cpp'
            code = player.read_text()
            fill = 'transformed || gradient ? state_.bounds[item.path] : Rect{}'
            assert code.count(fill) == 1
            old.write_text(code.replace(fill,'paint_path_bounds(path.path)').replace(
                'grown(state_.bounds[item.path], reach)', 'grown(paint_path_bounds(path.path), reach)'))
            print('recomputed bounds',flush=True)
            run('player',objects+[compile_one(old),probe])
            print('prepared bounds',flush=True)
        objects.append(compile_one(player))
        run('player',objects+[probe])
        if 'replay' in sys.argv:
            sys.exit(0)
        for target in ['vector_drawing_tests','theme_svg_resources_tests']:
            run(target,objects,target)
