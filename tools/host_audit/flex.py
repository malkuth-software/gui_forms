"""Rebuild the CSS units against the isolated checked M4 cache."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import json
import shlex
import subprocess
import sys

root = Path.cwd()
out = root / ".build/flex-check"
out.mkdir(exist_ok=True, parents=True)
work = Path(sys.argv[1]).resolve()
units = json.loads((root / ".build/host-audit/all.json").read_text())
def compile_unit(name):
    unit, = [u for u in units if u['file'].endswith('/' + name + '.cpp')]
    args = shlex.split(unit['command'])
    obj = out / (name + '.o')
    if 'quick' in sys.argv and name != 'layout_style_reader' and obj.exists():
        return str(obj)
    for flag, path in [('-o', obj), ('-MF', obj.with_suffix('.d'))]:
        if flag in args:
            args[args.index(flag) + 1] = str(path)
    if name == 'layout_style_reader' and 'opt' in sys.argv:
        args = [a for a in args if not a.startswith(('-fsanitize', '-fno-sanitize')) and a != '-O2']
        args.insert(1, '-O3')
    if name == 'layout_style_reader':
        args[args.index('-c') + 1] = str(root / 'tools/host_audit/flex.cpp')
    if subprocess.run(args, cwd=unit['directory']).returncode:
        raise RuntimeError('Could not compile ' + name)
    return str(obj)
with ThreadPoolExecutor(4) as pool:
    objects = list(pool.map(compile_unit, ['stock_anatomies','flex_solver','flex_panel','layout_style_property','grid_panel','block_panel','layout_style_reader']))
build = work / 'test-native'
commands = subprocess.check_output(['/opt/homebrew/bin/ninja', '-t', 'commands', 'gui_forms_animation_tests'], cwd=build, text=True).splitlines()
link = shlex.split(commands[-1].split(" && ")[1])
args = shlex.split(commands[-2])
index = link.index(args[args.index('-o') + 1])
link[index:index+1] = objects
exe = out / 'flex-check'
link[link.index('-o') + 1] = str(exe)
subprocess.run(link, cwd=build, check=True)
subprocess.run([exe], cwd=build, check=True)

if 'suite' in sys.argv:
    def check_case(name):
        # Recompile each standalone test against current layouts. Original
        # PCH and test archives describe the installed SDK.
        tests = work / 'gui_forms_tests/tests'
        compile_args = args.copy()
        obj = out / (name + '.o')
        compile_args[1:1] = ['-I' + str(root), '-I' + str(root / 'include')]
        for flag, path in [('-o', obj), ('-MF', obj.with_suffix('.d')), ('-c', tests / (name + '.cpp'))]:
            if flag in compile_args:
                compile_args[compile_args.index(flag) + 1] = str(path)
        subprocess.run(compile_args, cwd=build, check=True)
        testlink = link.copy()
        testlink[testlink.index(str(out / 'layout_style_reader.o'))] = str(obj)
        testlink.insert(1, str(out / "reader.o"))
        binary = out / name
        testlink[testlink.index('-o') + 1] = str(binary)
        subprocess.run(testlink, cwd=build, check=True)
        argv = [binary, tests / 'layout_corpus'] if name == 'layout_style_tests' else [binary]
        subprocess.run(argv, cwd=build, check=True, timeout=150)
    unit, = [u for u in units if u['file'].endswith('/layout_style_reader.cpp')]
    coreargs = shlex.split(unit['command'])
    for flag, path in [('-o', out / 'reader.o'), ('-MF', out / 'reader.d')]:
        coreargs[coreargs.index(flag)+1] = str(path)
    subprocess.run(coreargs, cwd=unit['directory'], check=True)
    with ThreadPoolExecutor(3) as pool:
        list(pool.map(check_case, ['layout_style_tests','flex_panel_tests','grid_panel_tests','block_panel_tests']))
