"""Compile the isolated probe with the local animation consumer's sanitizer flags."""
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

build = Path(sys.argv[1]).resolve() / 'test-native'
commands = subprocess.check_output(['/opt/homebrew/bin/ninja', '-t', 'commands', 'gui_forms_animation_tests'],
                                   cwd=build, text=True).splitlines()
compile_args = shlex.split(commands[-2])
link_args = shlex.split(commands[-1].split(' && ')[1])
with tempfile.TemporaryDirectory(dir=build) as scratch:
    dest = Path(scratch)
    obj = compile_args[compile_args.index('-o') + 1]
    compile_args[compile_args.index('-c') + 1] = str(Path(__file__).resolve().with_suffix('.cpp'))
    compile_args[compile_args.index('-o') + 1] = str(dest / 'probe.o')
    if '-MF' in compile_args:
        compile_args[compile_args.index('-MF') + 1] = str(dest / 'probe.d')
    compile_args.insert(1, '-I' + str(Path('include').resolve()))
    link_args[link_args.index(obj)] = str(dest / 'probe.o')
    link_args[link_args.index('-o') + 1] = str(dest / 'probe')
    for command in (compile_args, link_args, [str(dest / 'probe')]):
        code = subprocess.call(command, cwd=build)
        if code:
            sys.exit(code)
