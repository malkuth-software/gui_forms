"""Link fresh gauge objects into an isolated checked M4 probe."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import shlex
import json
import subprocess
import sys
root = Path.cwd()
build = Path(sys.argv[1])/'test-native'
out = root/'.build/gauge-check'
out.mkdir(exist_ok=True,parents=True)
units = json.loads((root/'.build/host-audit/all.json').read_text())
def compile_unit(name):
    unit, = [u for u in units if u['file'].endswith('/' + name + '.cpp')]
    args = shlex.split(unit['command'])
    obj = out / (name + '.o')
    for flag, path in [('-o', obj), ('-MF', obj.with_suffix('.d'))]:
        if flag in args:
            args[args.index(flag) + 1] = str(path)
    subprocess.run(args,cwd=unit['directory'],check=True)
    return str(obj)
with ThreadPoolExecutor(3) as pool:
    objects = list(pool.map(compile_unit,['gauge_base','radial_gauge','linear_gauge']))
commands = subprocess.check_output(['/opt/homebrew/bin/ninja','-t','commands','gui_forms_animation_tests'],cwd=build,text=True).splitlines()
link = shlex.split(commands[-1].split(" && ")[1])
args = shlex.split(commands[-2])
index = link.index(args[args.index('-o') + 1])
obj = out/'probe.o'
link[index:index+1] = [str(obj),*objects]
args.insert(1,'-I'+str(root/'include'))
for flag,path in [('-c',Path(__file__).with_suffix('.cpp').resolve()),('-o',obj),('-MF',out/'probe.d')]:
    if flag in args:
        args[args.index(flag)+1]=str(path)
subprocess.run(args,cwd=build,check=True)
exe = out/'probe'
link[link.index('-o')+1] = str(exe)
subprocess.run(link,cwd=build,check=True)
subprocess.run([exe],cwd=build,check=True,timeout=90)
