"""Run the private M4 checks in order and summarize only actionable failures."""

import argparse
from pathlib import Path
import re
import subprocess
import sys
import time


DIAGNOSTIC = re.compile(r'error:|FAILED:|Error at |Sanitizer:|\*\*\*Failed|\*\*\*Exception|Traceback')


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('baseline', type=Path)
    parser.add_argument('workspace', type=Path)
    parser.add_argument('--consumer', choices=('none', 'pack', 'relink'), default='none')
    arguments = parser.parse_args()
    root = Path(__file__).resolve().parent
    workspace = arguments.workspace.resolve()
    if workspace == arguments.baseline.resolve() or workspace == arguments.baseline.resolve().parents[2]:
        parser.error('Choose a workspace separate from the baseline')
    workspace.mkdir(exist_ok=True)
    python = [sys.executable, '-B']
    paths = [str(arguments.baseline.resolve()), str(workspace)]
    steps = [
        ('library', python + [str(root / 'rebuild.py'), *paths]),
        ('owners-and-kernels', ['bash', str(root / 'check.sh'), paths[0]]),
        ('arithmetic', ['bash', str(root / 'prove.sh')]),
        ('audit-fixture', python + [str(root / 'audit.py'), '--self-test']),
        ('audit', python + [str(root / 'audit.py'), '--lint', '--summary']),
    ]
    if arguments.consumer != 'none':
        options = ['--relink'] if arguments.consumer == 'relink' else []
        steps.append(('consumer', python + [str(root / 'consumer.py'), *paths, *options]))
    for name, command in steps:
        log = workspace / ('supervise-' + name + '.log')
        started = time.monotonic()
        with log.open('w') as output:
            status = subprocess.run(command, stdout=output, stderr=subprocess.STDOUT)
        print(f'{name} rc={status.returncode} seconds={time.monotonic() - started:.1f} {log}', flush=True)
        if status.returncode:
            # Never attribute a stale failure from a previous run to this build.
            details = log.read_text(errors='replace')
            for file in ('configure', 'build', 'test-configure', 'test-build-output', 'test-output'):
                other = workspace / (file + '.log')
                if str(other) in details and other.is_file():
                    details += '\n' + other.read_text(errors='replace')
            failures = [line[:400] for line in details.splitlines() if DIAGNOSTIC.search(line)]
            print('\n'.join(failures[:12]) if failures else details[-1800:])
            return status.returncode
    return 0


if __name__ == '__main__':
    sys.exit(main())
