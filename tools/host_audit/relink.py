"""Rebuild affected archive members and relink selected ASan consumers in isolation."""
from pathlib import Path
import json
import shlex
import shutil
import subprocess
import sys
import tempfile

work, tests = (Path(arg).resolve() for arg in sys.argv[1:])
build = work / 'test-native'
out = Path(tempfile.mkdtemp(dir=work, prefix='host-checks-'))
print(out, flush=True)
objects = {}
sources = {'window_scheduler.cpp', 'macos_application_run.mm', 'macos_window_delegates.mm',
           'macos_host_start.mm', 'macos_splashscreen.mm', 'appkit_desktop_notifications.mm',
           'macos_view.mm', 'macos_view_input.mm', 'macos_view_scheduling.mm', 'macos_view_diagnostics.mm', 'skia_raster.cpp'}
for unit in json.loads(Path('.build/host-audit/all.json').read_text()):
    source = Path(unit['file'])
    if source.name not in sources:
        continue
    sources.remove(source.name)
    args = shlex.split(unit['command'])
    target = Path(args[args.index('-o') + 1])
    library = 'lib' + next(part[:-4] for part in target.parts if part.endswith('.dir')) + '.a'
    obj = out / target.name
    for flag, path in [('-o', obj), ('-MF', obj.with_suffix('.d'))]:
        if flag in args:
            args[args.index(flag) + 1] = str(path)
    if library == 'libgui_forms_core.a':
        args.append('-Werror=thread-safety')
    print('compiling', obj.name, flush=True)
    subprocess.run(args, cwd=unit['directory'], check=True)
    objects.setdefault(library, []).append(str(obj))
if sources:
    sys.exit(str(sources))
for library, members in objects.items():
    copy = out / library
    shutil.copyfile(work / 'build' / library, copy)
    subprocess.run(['/opt/homebrew/opt/llvm/bin/llvm-ar', 'rcs', copy, *members], check=True)
    contents = subprocess.check_output(['ar', '-t', copy], text=True).splitlines()
    for item in members:
        if contents.count(Path(item).name) != 1:
            sys.exit('unexpected archive contents')
failed = []
for case in ['frame_scheduler_tests', 'threading_tests', 'dispatcher_tests', 'borrowed_view_tests',
             'skia_smoke', 'skia_splash_bake_tests', 'offscreen_capture_tests', 'macos_termination_fixture']:
    target = 'gui_forms_' + case
    commands = subprocess.check_output(['ninja', '-t', 'commands', target], cwd=build, text=True).splitlines()
    link = shlex.split(commands[-1].split(' && ')[1])
    program = out / link[link.index('-o') + 1]
    if not program.is_relative_to(out):
        sys.exit('expected relative consumer path')
    program.parent.mkdir(parents=True, exist_ok=True)
    link[link.index('-o') + 1] = str(program)
    link = [str(out / Path(a).name) if Path(a).name in objects else a for a in link]
    subprocess.run(link, cwd=build, check=True)
    args = [str(program)]
    if case == 'borrowed_view_tests':
        args.append('plain')
    if case == 'macos_termination_fixture':
        bundle = target + '.app'
        shutil.copyfile(build / bundle / 'Contents/Info.plist', out / bundle / 'Contents/Info.plist')
        args = ['sh', str(tests / 'tests/run_macos_termination_fixture.sh'), str(out / bundle)]
    log = out / (case + '.log')
    with log.open('w') as stream:
        result = subprocess.run(args, cwd=build, stdout=stream, stderr=subprocess.STDOUT, timeout=90)
    print(case, result.returncode, flush=True)
    if result.returncode:
        print(log.read_text()[:380])
        failed.append(case)
sys.exit(int(bool(failed)))
