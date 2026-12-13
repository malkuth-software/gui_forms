"""Measure the Forms JSON tree builder against the pinned STX JSON reader."""
import json
from pathlib import Path
import shlex
import subprocess
import sys

root = Path.cwd()
work = Path(sys.argv[1]).resolve()
stx = root.parent / 'stx-23523073032d' / 'stx_json'
out = root / '.build/json-perf'
out.mkdir(parents=True, exist_ok=True)
source = root / 'src/core/json/json_reader/json_reader.cpp'
baseline = out / 'baseline.cpp'
if 'save' in sys.argv:
    if baseline.exists():
        raise RuntimeError('baseline exists')
    baseline.write_bytes(source.read_bytes())
    sys.exit(0)
unit, = [u for u in json.loads((root / '.build/host-audit/all.json').read_text())
         if u['file'].endswith('/core/json/json_reader/json_reader.cpp')]
commands = subprocess.check_output(['/opt/homebrew/bin/ninja', '-t', 'commands',
                                    'gui_forms_animation_tests'], cwd=work / 'test-native', text=True).splitlines()
link = shlex.split(commands[-1].split(' && ')[1])
original = next(s for s in link if s.endswith('animation_tests.cpp.o'))
fingerprints = []
for label, path in [('before', baseline), ('after', source), ('checked', source)]:
    folder = out / label
    folder.mkdir(exist_ok=True)
    args = shlex.split(unit['command'])
    args = [s for s in args[:args.index('-MD')] if not s.startswith('-fplugin')]
    if label != 'checked':
        args = [s for s in args if not s.startswith(('-fsanitize', '-fno-sanitize')) and s != '-O2']
        args.insert(1, '-O3')
    args[1:1] = ['-iquote', str(source.parent), '-I' + str(root / 'include')]
    obj = folder / 'adapter.o'
    subprocess.run(args + ['-c', str(path), '-o', str(obj)], cwd=unit['directory'], check=True)
    document = (work.parent / 'san-399797694/.build/native-macos-arm64/gui-forms-sanitize/_deps/'
                'gui_forms_stx-src/stx_json/src/document.cpp' if label == 'before' else stx / 'src/document.cpp')
    document_obj = folder / 'stx_document.o'
    subprocess.run(args + ['-I' + str(stx / 'include'),
                  '-I' + str(root.parent / 'stxlib-0fccd0572158/include'),
                  '-c', str(document), '-o', str(document_obj)], cwd=unit['directory'], check=True)
    core_objects = []
    if label != 'before':
        core_document = root.parent / 'stxlib-0fccd0572158/src/algorithms/json/document.cpp'
        core_obj = folder / 'stxlib_document.o'
        subprocess.run(args + ['-I' + str(root.parent / 'stxlib-0fccd0572158/src'),
                       '-I' + str(root.parent / 'stxlib-0fccd0572158/include'),
                       '-c', str(core_document), '-o', str(core_obj)], cwd=unit['directory'], check=True)
        core_objects.append(str(core_obj))
    test = folder / 'json_perf.o'
    subprocess.run(args + ['-c', str(root / 'tools/host_audit/json_perf.cpp'), '-o', str(test)],
                   cwd=unit['directory'], check=True)
    command = link.copy()
    command[command.index(original)] = str(test)
    command[1:1] = [str(obj), str(document_obj), *core_objects]
    executable = folder / 'json_perf'
    command[command.index('-o') + 1] = str(executable)
    subprocess.run(command, cwd=work / 'test-native', check=True)
    print(label, flush=True)
    inputs = [root / 'assets/fonts/font-substitution.json',
              root / 'assets/fonts/language-font-provenance.json',
              root / 'demo/themes/gallery/theme.json']
    result = subprocess.run([executable, *inputs], cwd=work / 'test-native', check=True,
                            capture_output=True, text=True)
    print(result.stdout, end='', flush=True)
    fingerprints.append([line for line in result.stdout.splitlines() if line.startswith('fingerprint ')])
if fingerprints[0] != fingerprints[1] or fingerprints[1] != fingerprints[2]:
    raise RuntimeError('valid JSON trees differed')
print('valid tree fingerprints equal', flush=True)
