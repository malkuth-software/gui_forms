"""Time valid XML, Gallery syntax and panel models in the M4 mirror."""
import concurrent.futures
import json
from pathlib import Path
import shlex
import subprocess
import sys

root = Path.cwd()
work, lib = [Path(s).resolve() for s in sys.argv[1:3]]
build = work/'test-native'
out = root/'.build/xml-perf'
out.mkdir(exist_ok=True,parents=True)
units = json.loads((root/'.build/host-audit/all.json').read_text())
unit, = [u for u in units if u['file'].endswith('/core/xml/xml_document/xml_document.cpp')]
form = root/'src/core/form_language/form_model/form_model.cpp'
reference = out/'form_model.cpp'
if 'save-reference' in sys.argv:
    with reference.open('xb') as stream:
        stream.write(form.read_bytes())
    sys.exit(0)

def compile_file(source):
    unit_name = 'svg-' + source.name if 'stx_svg' in source.parts else source.name
    obj = folder/(unit_name + '.o')
    args = shlex.split(unit['command'])
    args = [s for s in args[:args.index('-MD')] if not s.startswith('-fplugin')]
    if mode != 'checked':
        args = [s for s in args if not s.startswith(('-fsanitize','-fno-sanitize')) and s != '-O2']
        args.insert(1,'-O3')
    if mode == 'surface':
        args.insert(1,'-DSTXLIB_XML_BOUNDED_ONLY=1')
    if 'algorithms' in source.parts:
        args.extend(['-fno-exceptions','-fno-rtti'])
    if 'stx_svg' in source.parts or source.name in ('svg_cost.cpp','old-svg.cpp'):
        args[1:1] = ['-I'+str(svg/'include'), '-iquote',str(svg/'src')]
    args[1:1] = ['-iquote',str(form.parent),'-I'+str(source_tree/'include'),'-I'+str(source_tree/'src'),'-I'+str(root/'include')]
    subprocess.run(args+['-c',str(source),'-o',str(obj)],cwd=unit['directory'],check=True)
    return str(obj)

def run(bench):
    ninja = '/opt/homebrew/bin/ninja'
    lines = subprocess.check_output([ninja,'-t','commands','gui_forms_animation_tests'],cwd=build,text=True).splitlines()
    link = shlex.split(lines[-1].split(' && ')[1])
    obj = next(s for s in link if s.endswith('animation_tests.cpp.o'))
    index = link.index(obj)
    link[index:index+1] = objects
    exe = folder/bench
    link[link.index('-o')+1] = str(exe)
    subprocess.run(link,cwd=build,check=True)
    subprocess.run([exe,*sorted((root/'demo/pages').glob('*.form'))],cwd=build,check=True,timeout=120)

for mode in sys.argv[3:]:
    if mode not in ('before','after','checked','parser','surface'):
        raise ValueError(mode)
    source_tree = lib/'.build/xml-before-6790bc26' if mode == 'before' else lib
    folder = out/mode
    folder.mkdir(exist_ok=True)
    print(mode,flush=True)
    sources = sorted((source_tree/'src/algorithms/xml').glob('*.cpp'))
    if mode == 'surface':
        for source in sources:
            if source.name != 'allocating.cpp':
                compile_file(source)
        subprocess.run([sys.executable, '-I', lib/'tools/check_object_surface.py',
                        '--config', lib/'tools/object_surface/xml_bounded.toml', '--family','posix',
                        '--nm','/opt/homebrew/opt/llvm/bin/llvm-nm','--objects',folder],check=True)
        continue
    sources.extend([root/'tools/host_audit/xml_cost.cpp',reference if mode in ('before','parser') else form])
    with concurrent.futures.ThreadPoolExecutor(5) as pool:
        objects = list(pool.map(compile_file,sources))
    run('xml-perf')
    if mode in ('before','after'):
        svg = root.parent/'stx-23523073032d/stx_svg'
        # Match the same SVG code to both XML parsers. Restore only
        # location storage for the pre-audit measurement.
        objects = objects[:-2]
        units_svg = sorted((svg/'src').glob('*.cpp'))
        if mode == 'before':
            reader = svg/'src/reader.cpp'
            original = folder/'old-svg.cpp'
            original.write_text(reader.read_text().replace('plan.locations = false;', 'plan.locations = true;'))
            units_svg[units_svg.index(reader)] = original
        with concurrent.futures.ThreadPoolExecutor(5) as pool:
            objects.extend(pool.map(compile_file,units_svg+[root/'tools/host_audit/svg_cost.cpp']))
        run('svg-perf')
