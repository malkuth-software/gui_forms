#!/bin/sh
# Writes the exception facts of every first-party unit in a compile database
# (gate G-EXC-1). Usage, from the gui_forms checkout:
#   sh tools/exception_graph/run.sh <build-directory> <facts-directory> [jobs]
# The build directory holds compile_commands.json (CMAKE_EXPORT_COMPILE_COMMANDS);
# each unit's facts go to <facts-directory>/<n>.facts.gz. Then:
#   python3 -B tools/check_exception_edges.py graph --facts <facts-directory>
set -eu
here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/../.." && pwd)"
build="$1"
facts="$2"
jobs="${3:-8}"
tool="${EXCEPTION_FACTS:-$root/build/exception_graph/exception_facts}"
[ -x "$tool" ] || sh "$here/build.sh" "$(dirname "$tool")"
rm -rf "$facts"
mkdir -p "$facts"
python3 -B - "$build/compile_commands.json" "$root" > "$facts/units.txt" <<'PY'
import json, sys, os
units = json.load(open(sys.argv[1]))
root = os.path.realpath(sys.argv[2]) + os.sep
seen = set()
for unit in units:
    path = os.path.realpath(os.path.join(unit.get('directory', ''), unit['file']))
    if not path.startswith(root) or '/third_party/' in path or path in seen:
        continue
    seen.add(path)
    print(path)
PY
awk '{ print NR "\t" $0 }' "$facts/units.txt" | xargs -P "$jobs" -L 1 sh -c \
    '"$0" -p "$1" --root "$2" --out "$3/$4.facts" "$5" >/dev/null 2>&1 || echo "exception_facts: failed on $5" >&2; [ -f "$3/$4.facts" ] && gzip -f "$3/$4.facts"; true' \
    "$tool" "$build" "$root" "$facts" 2>&1 | sed 's/^/  /' >&2 || true
written="$(ls "$facts"/*.facts.gz 2>/dev/null | wc -l | tr -d ' ')"
listed="$(wc -l < "$facts/units.txt" | tr -d ' ')"
echo "exception facts: $written of $listed units in $facts"
# A unit without facts hides its throws from the graph: the gate fails rather
# than prove less than it says.
if [ "$written" != "$listed" ]; then
    echo "exception facts: $((listed - written)) unit(s) without facts; the graph would be incomplete" >&2
    exit 1
fi
