"""Build the attachment experiment in an isolated copy of the core archive."""
from pathlib import Path
import concurrent.futures
import json
import shlex
import shutil
import subprocess
import sys

work = Path(sys.argv[1]).resolve()
build = work / 'test-native'
root = Path.cwd()
optimized = 'optimized' in sys.argv
out = root / ('.build/attachment-opt' if optimized else '.build/attachment')
out.mkdir(parents=True, exist_ok=True)
units = json.loads((root / '.build/host-audit/all.json').read_text())
members = ['control/control/control.cpp', 'host/session/host_session.cpp',
           'window/lifecycle/window_lifecycle.cpp', 'surface_root/lifecycle/surface_root_lifecycle.cpp',
           'surface_root/surface_root.cpp', 'surface_root/surface_root_tree.cpp', 'tracker/segment/segment.cpp']
ninja = '/opt/homebrew/bin/ninja'
ar = '/opt/homebrew/opt/llvm/bin/llvm-ar'
def compile_member(member):
    unit, = [u for u in units if u['file'].endswith('/src/' + member)]
    args = shlex.split(unit['command'])
    obj = out / Path(args[args.index('-o') + 1]).name
    if 'refresh' not in sys.argv and obj.exists() and obj.stat().st_mtime_ns > Path(unit['file']).stat().st_mtime_ns:
        return obj
    for flag, path in [('-o', obj), ('-MF', obj.with_suffix('.d'))]:
        if flag in args:
            args[args.index(flag) + 1] = str(path)
    print('compile', obj.name, flush=True)
    subprocess.run(args, cwd=unit['directory'], check=True)
    return obj

# Compile the actual ABI table too. The fixture exercises its private
# guard without installing a replacement ABI library.
table = compile_member('abi/stable/tables/abi_controls.cpp')
overlays = compile_member('abi/stable/tables/abi_overlays.cpp')
registry = compile_member('abi/stable/registry/abi_registry.cpp')
lib = out / 'libgui_forms_core.a'
if optimized:
    lib = work / "attachment-opt/build" / lib.name
else:
    with concurrent.futures.ThreadPoolExecutor(4) as pool:
        objects = list(pool.map(compile_member, ['core/' + path for path in members]))
    shutil.copyfile(work / 'build' / lib.name, lib)
    subprocess.run([ar, 'rcs', lib, *objects], check=True)
    contents = subprocess.check_output([ar, 't', lib], text=True).splitlines()
    for obj in objects:
        assert contents.count(obj.name) == 1, obj

def run(case):
    probe = case == 'attachment'
    target = 'gui_forms_' + ('animation_tests' if probe else case)
    commands = subprocess.check_output([ninja, '-t', 'commands', target], cwd=build, text=True).splitlines()
    runner = 'test_launcher.c.o' in commands[-1]
    line = commands[-3] if runner else commands[-1]
    link = shlex.split(line.split(' && ')[1])
    assert any(Path(s).name == lib.name for s in link)
    link = [str(lib) if Path(s).name == lib.name else s for s in link]
    if probe:
        args = shlex.split(commands[-2])
        obj = args[args.index('-o') + 1]
        link[link.index(obj)] = str(out / 'attachment.o')
        if optimized:
            # Keep checked borrows to match this SDK. The prebuilt STX
            # libraries still need sanitizer runtimes at link time.
            args = [s for s in args if not s.startswith(('-fsanitize', '-fno-sanitize')) and s != '-O2']
            args.insert(1, '-O3')
        args.insert(1, '-I' + str(root / 'include'))
        for flag, path in [('-o', out / 'attachment.o'), ('-MF', out / 'attachment.d'),
                           ('-c', Path(__file__).resolve().with_suffix('.cpp'))]:
            if flag in args:
                args[args.index(flag) + 1] = str(path)
        subprocess.run(args, cwd=build, check=True)
        # Exercise the actual registry and C table entries in process.
        # Keep the ABI target's dependencies and replace only its output
        # type, export list, table object and isolated core.
        link_dir = work / 'build'
        lines = subprocess.check_output([ninja, '-t', 'commands', 'gui_forms_abi'], cwd=link_dir, text=True).splitlines()
        command, = [s for s in lines if ' -dynamiclib ' in s and ' -o libgui_forms_abi.' in s]
        link = shlex.split(command.split(' && ')[1])
        link.remove('-dynamiclib')
        start = link.index('-exported_symbols_list') - 1
        del link[start:start+4]
        for flag in ['-compatibility_version', '-current_version', '-install_name']:
            index = link.index(flag)
            del link[index:index+2]
        assert sum(Path(s).name == table.name for s in link) == 1
        if 'baseline' in sys.argv:
            assert (link_dir / next(s for s in link if Path(s).name == table.name)).exists()
        else:
            link = [str(table) if Path(s).name == table.name else s for s in link]
        link = [str(lib) if Path(s).name == lib.name else s for s in link]
        assert sum(Path(s).name == registry.name for s in link) == 1
        if 'registry-baseline' not in sys.argv:
            link = [str(registry) if Path(s).name == registry.name else s for s in link]
        assert sum(Path(s).name == overlays.name for s in link) == 1
        if 'overlay-baseline' not in sys.argv:
            link = [str(overlays) if Path(s).name == overlays.name else s for s in link]
        link.insert(1, str(out / 'attachment.o'))
    else:
        link_dir = build
    exe = out / case
    link[link.index('-o') + 1] = str(exe)
    subprocess.run(link, cwd=link_dir, check=True)
    result = subprocess.run([exe, target] if runner else [exe], cwd=build, timeout=120, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    (out / (case + '.log')).write_text(result.stdout)
    print(case, result.returncode, result.stdout[:1500] if probe or result.returncode else '', flush=True)
    return result.returncode

failed = run('attachment')
if 'suite' in sys.argv:
    for case in ['retained_lifetime_tests','callback_lifetime_tests','window_teardown_tests','dispatcher_tests','paint_keep_tests','paint_group_tests','paint_list_tests','paint_marks_tests']:
        failed |= run(case)
sys.exit(failed)
