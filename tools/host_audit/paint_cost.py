"""Isolated M4 comparison with the original sources saved once before tuning."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import json
import shlex
import subprocess
import sys

root = Path.cwd()
work = Path(sys.argv[1])
out = root / '.build/paint-cost'
sources = [root / s for s in ["src/core/engine/lcd/lcd_film.cpp","src/core/drawing/bitmap/bitmap.cpp","src/core/resources/stock_icons/stock_icon_cache.cpp"]]
reference = out / 'reference'
if sys.argv[2] == 'save':
    reference.mkdir(parents=True)
    for source in sources:
        (reference / source.name).write_bytes(source.read_bytes())
    sys.exit(0)
units = json.loads((root/'.build/host-audit/all.json').read_text())
ninja = '/opt/homebrew/bin/ninja'
build = work/'test-native'
commands = subprocess.check_output([ninja, '-t','commands','gui_forms_animation_tests'],cwd=build,text=True)
link = shlex.split(commands.splitlines()[-1].split(' && ')[1])
original = next(s for s in link if s.endswith('animation_tests.cpp.o'))

def compile_one(source):
    unit, = [u for u in units if u['file'].endswith('/'+str(source.relative_to(root)))]
    args = shlex.split(unit['command'])
    args = [s for s in args[:args.index('-MD')] if not s.startswith('-fplugin')]
    if label != 'checked':
        args = [s for s in args if not s.startswith(('-fsanitize','-fno-sanitize')) and s != '-O2']
        args.insert(1,'-O3')
    path = reference/source.name if label == 'before' else source
    obj = folder/(source.name+'.o')
    args[1:1] = ['-iquote',str(source.parent),'-I'+str(root/'include')]
    if source == sources[0]:
        args.extend(['-include',str(path)])
        path = root/'tools/host_audit/paint_cost.cpp'
    if source.name == 'skia_executor.cpp':
        args.extend(['-include',str(path)])
        path = root/'tools/host_audit/paint_remap.cpp'
    subprocess.run(args+['-c',str(path),'-o',str(obj)],cwd=unit['directory'],check=True)
    return str(obj)

for label in sys.argv[2:]:
    folder = out/label
    folder.mkdir(exist_ok=True)
    with ThreadPoolExecutor(3) as pool:
        objects = list(pool.map(compile_one,sources))
    if label != 'before':
        probe = compile_one(root/'src/render/skia/executor/skia_executor.cpp')
        lines = subprocess.check_output([ninja,'-t','commands','gui_drawing_skia_tests'],
                                        cwd=build,text=True).splitlines()
        line = next(line for line in reversed(lines) if ' && ' in line and
                    'drawing_skia_tests.cpp.o' in line and ' -o ' in line)
        skia = shlex.split(line.split(' && ')[1])
        at = next(i for i,s in enumerate(skia) if s.endswith('/drawing_skia_tests.cpp.o'))
        skia[at:at+1] = [probe,objects[1]]
        skia[skia.index('-o')+1] = str(folder/'paint-remap')
        subprocess.run(skia,cwd=build,check=True)
        subprocess.run([folder/'paint-remap'],cwd=build,check=True,timeout=60)
    cmd = link.copy()
    index = cmd.index(original)
    cmd[index:index+1] = objects
    exe = folder/'paint-cost'
    cmd[cmd.index('-o')+1] = str(exe)
    subprocess.run(cmd,cwd=build,check=True)
    print(label,flush=True)
    subprocess.run([exe,folder/'output'],cwd=build,check=True,timeout=120)
    if label != 'before':
        import filecmp
        if not filecmp.cmp(out/'before/output',folder/'output',shallow=False):
            raise RuntimeError('Pixel difference')
        print('All output bytes equal',flush=True)
