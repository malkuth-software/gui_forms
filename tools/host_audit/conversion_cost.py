"""Syntax-only migration sample. Run in the checked M4 mirror with the host audit database."""
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import re
import shlex
import subprocess

out = Path.cwd() / '.build/conversion-audit'
header = Path('gui_forms/borrow/borrowed_view/borrowed_view.hpp')
source = (Path('include') / header).read_text()
selected = {'part_painting.cpp', 'control.cpp', 'surface_root_tree.cpp', 'prepared_storage.cpp',
            'live_surface_write_lease.cpp', 'live_surface_frame.cpp', 'display_extent.cpp',
            'window_visual_inspection.cpp', 'host_session.cpp', 'window_lifecycle.cpp',
            'surface_root.cpp', 'control_dispatcher.cpp'}
units = [u for u in json.loads(Path('.build/host-audit/all.json').read_text())
         if '/src/core/' in u['file'] and Path(u['file']).name in selected]
assert len(units) == len(selected)
def check(unit):
    args = shlex.split(unit['command'])
    assert '-DGUI_FORMS_CHECKED_BORROWS=1' in args
    args = args[:args.index('-MD')] + ['-fsyntax-only', '-ferror-limit=0', unit['file']]
    proc = subprocess.run([args[0], '-I' + str(folder), *args[1:]], cwd=unit['directory'],
                          capture_output=True, text=True)
    (folder / (Path(unit['file']).name + '.log')).write_text(proc.stderr)
    issues = set(re.findall(r'^.*?/(src/[^:]+:\d+|(?:include/)?gui_forms/[^:]+:\d+):\d+: (?:fatal )?error:', proc.stderr, re.M))
    if proc.returncode and not issues:
        raise RuntimeError(proc.stderr[:600])
    return issues

for mode in ['baseline', 'span', 'text', 'pointer', 'all', 'leaves']:
    folder = out / mode
    target = folder / header
    target.parent.mkdir(exist_ok=True, parents=True)
    changed = source
    for kind, name in [('span','std::span<Other>'), ('text','std::string_view'), ('pointer','Target*')]:
        if mode in (kind, 'all', 'leaves'):
            signature = 'operator ' + name + '() const noexcept'
            assert signature + ' {\n        detail::require_current' in source
            changed = changed.replace(signature, 'explicit ' + signature, 1)
    if mode == 'leaves':
        # Isolate downstream use after the comparison and unchecked_view
        # implementations explicitly opt into their existing conversions.
        changed = re.sub(r'(const std::(?:string_view|span<Element>) (?:plain|left_text|right_text)|Target\* const plain) = (view|pointer|left|right);', r'\1(\2);', changed)
    target.write_text(changed)
    with ThreadPoolExecutor(6) as pool:
        results = list(pool.map(check, units))
    locations = sorted(set().union(*results))
    print(mode, len(results), 'units', sum(map(bool, results)), 'failed', len(locations),
          'unique diagnostic lines', locations[:5], flush=True)
    (folder / 'locations.txt').write_text('\n'.join(locations))
    if mode == 'baseline':
        assert not locations
