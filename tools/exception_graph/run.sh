#!/bin/sh
# Writes the exception facts of every first-party unit in a compile database
# (gate G-EXC-1). Usage, from the gui_forms checkout:
#   sh tools/exception_graph/run.sh <build-directory> <facts-directory> [jobs]
# The build directory holds compile_commands.json (CMAKE_EXPORT_COMPILE_COMMANDS);
# each C++ unit's facts go to <facts-directory>/<n>.facts.gz. Then:
#   python3 -B tools/check_exception_edges.py graph --facts <facts-directory>
# Works on a Linux or a macOS database (the tool adjusts each command:
# exception_facts.cpp, adjust_command).
#
# C and Objective-C units (.c, .m) have no exceptions: they are listed in
# <facts-directory>/c_units.txt as "C unit, no edges" and not run. Every C++
# unit runs on its own, so one that fails costs only itself: it is named in
# <facts-directory>/failed.txt with the tool's last lines, the others keep
# their facts, and the script exits 1 at the end (a unit without facts hides
# its throws from the graph, so the gate fails rather than prove less than it
# says). Run the graph check on the facts anyway to see the findings.
set -eu
here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/../.." && pwd)"
build="$1"
facts="$2"
jobs="${3:-8}"
tool="${EXCEPTION_FACTS:-$root/build/exception_graph/exception_facts}"
# Rebuilt when its source or recipe changed (by content: a synced checkout's
# times say nothing).
stamp="$(cat "$here/exception_facts.cpp" "$here/build.sh" | cksum | tr -d ' ')"
if [ ! -x "$tool" ] || [ "$(cat "$tool.stamp" 2>/dev/null || true)" != "$stamp" ]; then
    sh "$here/build.sh" "$(dirname "$tool")"
    printf '%s\n' "$stamp" > "$tool.stamp"
fi
# The old facts go first: when the fixtures below fail, the script stops
# with no facts, never with an earlier run's facts for the graph check to read.
rm -rf "$facts"
# The tool's regression fixtures (check_fixtures.py: catch (...) handlers,
# dependent types, lambdas, structured bindings, a C unit) before any unit.
python3 -B "$here/check_fixtures.py" --tool "$tool"
mkdir -p "$facts/log"
python3 -B - "$build/compile_commands.json" "$root" "$facts" <<'PY'
import json, sys, os
units = json.load(open(sys.argv[1]))
root = os.path.realpath(sys.argv[2]) + os.sep
facts = sys.argv[3]
seen = set()
cxx = []
c_units = []
for unit in units:
    path = os.path.realpath(os.path.join(unit.get('directory', ''), unit['file']))
    if not path.startswith(root) or '/third_party/' in path or path in seen:
        continue
    seen.add(path)
    if os.path.splitext(path)[1] in ('.c', '.m'):
        c_units.append(path)
    else:
        cxx.append(path)
with open(os.path.join(facts, 'units.txt'), 'w') as out:
    out.writelines(path + '\n' for path in cxx)
with open(os.path.join(facts, 'c_units.txt'), 'w') as out:
    out.writelines(path + '\tC unit, no edges\n' for path in c_units)
PY
# One unit: facts only when the tool succeeds and the file ends with END;
# otherwise the unit is named in failed.txt and its partial facts dropped.
awk '{ print NR "\t" $0 }' "$facts/units.txt" | xargs -P "$jobs" -L 1 sh -c '
    out="$3/$4.facts"
    if "$0" -p "$1" --root "$2" --out "$out" "$5" > "$3/log/$4.log" 2>&1 && [ "$(tail -n 1 "$out" 2>/dev/null)" = END ]; then
        gzip -f "$out"
        rm -f "$3/log/$4.log"
    else
        rm -f "$out"
        printf "%s\t%s\n" "$5" "$(tail -n 3 "$3/log/$4.log" | tr "\n" " ")" >> "$3/failed.txt"
    fi' "$tool" "$build" "$root" "$facts"
written="$(ls "$facts"/*.facts.gz 2>/dev/null | wc -l | tr -d ' ')"
listed="$(wc -l < "$facts/units.txt" | tr -d ' ')"
c_count="$(wc -l < "$facts/c_units.txt" | tr -d ' ')"
echo "exception facts: $written of $listed C++ units in $facts; $c_count C units, no edges (c_units.txt)"
if [ "$written" != "$listed" ]; then
    echo "exception facts: $((listed - written)) C++ unit(s) without facts (failed.txt; each tool log under log/):" >&2
    sed 's/^/  /' "$facts/failed.txt" >&2 || true
    exit 1
fi
