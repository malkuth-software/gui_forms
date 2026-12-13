"""Compile the XML core and link its real Forms consumers in isolated M4 outputs."""
import concurrent.futures
import json
from pathlib import Path
import shlex
import subprocess
import sys

root = Path.cwd()
work, lib = [Path(s).resolve() for s in sys.argv[1:3]]
out = root/'.build/xml-check'
out.mkdir(exist_ok=True,parents=True)
build = work/'test-native'
units = json.loads((root/'.build/host-audit/all.json').read_text())
unit, = [u for u in units if u['file'].endswith('/core/xml/xml_document/xml_document.cpp')]
ninja = '/opt/homebrew/bin/ninja'
def compile_file(source):
    obj = folder/(source.name + '.o')
    args = shlex.split(unit['command'])
    args = [s for s in args[:args.index('-MD')] if not s.startswith('-fplugin')]
    if optimized:
        args = [s for s in args if not s.startswith(('-fsanitize','-fno-sanitize')) and s != '-O2']
        args.insert(1,'-O3')
    if mode == 'surface':
        args.append('-DSTXLIB_XML_BOUNDED_ONLY=1')
    if source.name == 'xml_fuzz.cpp':
        args.insert(1,'-DSTXLIB_XML_FUZZ_STANDALONE=1')
    if 'algorithms' in source.parts:
        args.extend(['-fno-exceptions','-fno-rtti'])
    args[1:1] = ['-I'+str(source_tree/'include'),'-I'+str(source_tree/'src'),'-I'+str(lib/'tests'),'-I'+str(root/'include')]
    subprocess.run(args+['-c',str(source),'-o',str(obj)],cwd=unit['directory'],check=True)
    return str(obj)

def run(name,source=None,params=()):
    target = 'gui_forms_' + ('animation_tests' if source else name)
    lines = subprocess.check_output([ninja,'-t','commands',target],cwd=build,text=True).splitlines()
    runner = 'test_launcher.c.o' in lines[-1]
    link = shlex.split(lines[-3 if runner else -1].split(' && ')[1])
    if source:
        assert not runner
        obj = next(s for s in link if s.endswith('.cpp.o'))
        link[link.index(obj)] = compile_file(source)
    link[1:1] = objects
    exe = folder/name
    link[link.index('-o')+1] = str(exe)
    subprocess.run(link,cwd=build,check=True)
    if name == 'compare':
        with (folder/'records').open('wb') as output:
            subprocess.run([exe],cwd=build,stdout=output,check=True,timeout=120)
        return
    result = subprocess.run([exe,target] if runner else [exe,*params],cwd=build,timeout=180,
                            stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True)
    (folder/(name+'.log')).write_text(result.stdout)
    print(name,result.returncode,result.stdout[:1800],flush=True)
    result.check_returncode()

for mode in sys.argv[3:]:
    optimized = mode != 'checked'
    source_tree = lib/'.build/xml-before-6790bc26' if mode == 'before' else lib
    folder = out/mode
    folder.mkdir(exist_ok=True)
    print(mode,flush=True)
    if mode == 'surface':
        for src in sorted((source_tree/'src/algorithms/xml').glob('*.cpp')):
            if src.name != 'allocating.cpp':
                compile_file(src)
        subprocess.run([sys.executable, '-I', lib/'tools/check_object_surface.py',
                        '--config', lib/'tools/object_surface/xml_bounded.toml', '--family','posix',
                        '--nm','/opt/homebrew/opt/llvm/bin/llvm-nm','--objects',folder],check=True)
        continue
    with concurrent.futures.ThreadPoolExecutor(5) as pool:
        objects = list(pool.map(compile_file,sorted((source_tree/'src/algorithms/xml').glob('*.cpp'))))
    if optimized:
        run('compare',root/'tools/host_audit/xml_compare.cpp')
        run('xml-cost',root/'tools/host_audit/xml_cost.cpp',sorted((root/'demo/pages').glob('*.form')))
    else:
        run('compare',root/'tools/host_audit/xml_compare.cpp')
        for name in ('xml_tests','xml_bounded_tests'):
            run('lib-'+name,lib/'tests'/(name+'.cpp'))
        run('fuzz',lib/'fuzz/xml_fuzz.cpp')
        for name in ['xml_tests','form_syntax_tests','form_model_tests','form_fixture_tests']:
            run(name)

if {'before','after'}.issubset(sys.argv):
    import filecmp
    assert filecmp.cmp(out/'before/records',out/'after/records',shallow=False), "differential mismatch"
    if 'checked' in sys.argv:
        assert filecmp.cmp(out/'before/records',out/'checked/records',shallow=False)
    print("114048 equal record sets",flush=True)
