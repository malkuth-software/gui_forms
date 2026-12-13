"""Relink the two optional idle probes without touching the installed test app."""
from pathlib import Path
import json
import shlex
import subprocess
import sys

work, tests = (Path(arg).resolve() for arg in sys.argv[1:])
out = Path('.build/host-audit').resolve()
build = work / 'test-native'
target = 'gui_forms_macos_idle_visibility_tests'
commands = subprocess.check_output(['ninja', '-t', 'commands', target], cwd=build, text=True).splitlines()
objects = []


def compile_unit(command, directory, source, timing=False):
    args = shlex.split(command)
    obj = out / (source.stem + '.o')
    if timing:
        # The probe alone gets a process-local timestamp buffer. The timer
        # source and the deferred wake both run on the main thread. Flush
        # only after the experiment so no console I/O enters the samples.
        args.extend(['-iquote', str(source.parent)])
        text = source.read_text()
        if source.name == 'macos_view.mm':
            marker = 'void scheduled_wake_fired_steps(void* context) {'
            snippet = '    record_probe_source();'
            prefix = """#include <chrono>
#include <cstdio>
#include <array>
namespace {
std::array<long long, 512> source_times{};
std::size_t used{};
void record_probe_source() {
    if (used < source_times.size()) {
        source_times[used] = std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    ++used;
}
}
void flush_probe_source() {
    std::printf("source-count=%zu\\n", used);
    for (std::size_t i = 0; i < used && i < source_times.size(); ++i) {
        std::printf("source-ns=%lld\\n", source_times[i]);
    }
}
"""
        else:
            marker = 'const int result = run_focused_cpu_experiment();'
            prefix = 'void flush_probe_source();\n'
            snippet = '        flush_probe_source();'
        if text.count(marker) != 1:
            sys.exit('probe insertion point changed')
        source = out / source.name
        source.write_text(prefix + text.replace(marker, marker + '\n' + snippet))
    for flag, path in [('-o', obj), ('-MF', obj.with_suffix('.d')), ('-c', source)]:
        if flag in args:
            args[args.index(flag) + 1] = str(path)
    print('compiling', source, flush=True)
    subprocess.run(args, cwd=directory, check=True)
    objects.append(str(obj))


for unit in json.loads((out / 'all.json').read_text()):
    source = Path(unit['file'])
    if source.name == 'macos_view.mm':
        compile_unit(unit['command'], unit['directory'], source, timing=True)
    if source.name in ('macos_view_input.mm', 'macos_view_scheduling.mm', 'macos_view_diagnostics.mm'):
        compile_unit(unit['command'], unit['directory'], source)
if len(objects) != 4:
    sys.exit('native compile database changed')
src = tests / 'tests/macos_idle_visibility_tests.mm'
compile_line = next(line for line in commands if ' -c ' in line and src.name in line)
compile_unit(compile_line, build, src, timing=True)
link = shlex.split(commands[-1].split(' && ')[1])
obj_index = next(i for i, arg in enumerate(link) if arg.endswith(src.name + '.o'))
link[obj_index:obj_index + 1] = objects
program = out / 'probe'
link[link.index('-o') + 1] = str(program)
subprocess.run(link, cwd=build, check=True)
failed = False
for mode, name in [('--paint-cost-experiment', 'cost'), ('--focused-cpu-attribution', 'caret')]:
    log = out / (name + '-new.log')
    with log.open('w') as stream:
        result = subprocess.run([str(program), mode], stdout=stream, stderr=subprocess.STDOUT, cwd=build)
    print(mode, result.returncode, flush=True)
    for line in log.read_text().splitlines():
        if line.startswith(('cost-interval', 'cost-experiment', 'focused-cpu-rejected', 'focused-cpu-interval', 'focused-cpu-accepted', 'FAIL')):
            print(line[:280], flush=True)
    if result.returncode:
        failed = True
        print(log.read_text()[:250])
sys.exit(int(failed))
