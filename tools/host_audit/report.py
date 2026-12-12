"""Native supplement to G-EXC-1. Preserve the shared ledger and baseline."""
from pathlib import Path
import re
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import check_exception_edges as gate

facts = Path(sys.argv[1])
prefixes = ('src/host/macos/', 'src/surface/macos/', 'src/render/skia/', 'src/render/frame/', 'src/abi/drawing_skia_c_api.cpp')
units = (facts / 'units.txt').read_text().splitlines()
if not units or (facts / 'failed.txt').exists() or any(
        not (facts / f'{i}.facts.gz').is_file() for i in range(1, len(units) + 1)):
    sys.exit('incomplete extraction')
config = gate.load_config(Path('tools/exception_edges.toml'))
config.exempt = [item for item in config.exempt if item.path != 'src/surface/**']
graph = gate.read_facts(facts)
# These methods hand control back to AppKit or the main run loop.
# An arbitrary Objective-C helper can still propagate C++ exceptions to
# its caller. Do not declare every method to be an OS callback.
view = 'src/surface/macos/view/macos_view.mm'
selectors = ('drawRect:', 'mouseDown:', 'mouseUp:', 'mouseDragged:', 'scrollWheel:',
             'keyDown:', 'scheduledWake', 'displayLinkTick', 'drainPostedWork')
names_in_view = {name for name, path, _ in graph.names.values() if path == view}
for selector in selectors:
    name = 'GUIFormsView::' + selector
    if name not in names_in_view:
        sys.exit('missing native callback ' + name)
    config.edges.append(gate.Edge(view, re.compile(re.escape(name)), 'AppKit'))
print(len(selectors), 'window callbacks present', flush=True)
for prefix in prefixes:
    names = [key for key, (_, path, _) in graph.names.items() if path.startswith(prefix)]
    print(prefix, len(names), 'definitions,', sum('objc(' in key for key in names), 'Objective-C++ methods', flush=True)
    if not names:
        sys.exit('missing coverage ' + prefix)
findings = [item for item in gate.graph_findings(graph, config, Path.cwd()) if item[0].startswith(prefixes)]
for item in findings:
    print(*item)
print(len(units), 'units,', len(findings), 'native findings')
sys.exit(int(bool(findings)))
