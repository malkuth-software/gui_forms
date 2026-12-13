"""Compile the actual scheduler, then reject missing and wrong-receiver checks."""
from pathlib import Path
import json
import shlex
import subprocess
import sys

out = Path(sys.argv[1]).resolve()
unit = next(row for row in json.loads((out / 'all.json').read_text())
            if row['file'].endswith('/surface_root/scheduler/window_scheduler.cpp'))
source = Path(unit['file'])
args = shlex.split(unit['command'])
for flag in ['-MF', '-MT', '-o']:
    if flag in args:
        i = args.index(flag)
        del args[i:i+2]
args = [arg for arg in args if arg not in ('-MD', '-MMD', '-c', str(source))]
args.extend(['-fsyntax-only', '-Werror=thread-safety', '-iquote', str(source.parent)])
text = source.read_text()
guard = 'require_root_thread("frame schedule polling");'
if text.count(guard) != 1:
    sys.exit('poll guard changed')
for label, replacement in [('checked', guard), ('missing', ''),
                           ('other', 'extern SurfaceRoot& other_root(); other_root().' + guard)]:
    path = out / (label + '.cpp')
    path.write_text(text.replace(guard, replacement))
    run = subprocess.run([*args, str(path)], cwd=unit['directory'], text=True, capture_output=True)
    (out / (label + '.log')).write_text(run.stderr)
    errors = [line for line in run.stderr.splitlines() if 'error:' in line]
    if label == 'checked':
        valid = run.returncode == 0
    else:
        valid = (run.returncode != 0 and errors and all('thread-safety' in e for e in errors)
                 and all(any(name in e for e in errors) for name in ('frame_poll_requests_', 'frame_poll_invalidated_')))
    if not valid:
        sys.exit(run.stderr[:1300] or 'missing required diagnostic for ' + label)
    print(label, len(errors), 'affinity diagnostics')
