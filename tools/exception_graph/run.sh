#!/bin/sh
# Writes the exception facts of every first-party unit in a compile database
# (gate G-EXC-1). Usage, from the gui_forms checkout:
#   sh tools/exception_graph/run.sh <build-directory> <facts-directory> [jobs] [K/N]
# The build directory holds compile_commands.json (CMAKE_EXPORT_COMPILE_COMMANDS);
# each C++ unit's facts go to <facts-directory>/<n>.facts.gz, n its line in
# units.txt. Then:
#   python3 -B tools/check_exception_edges.py graph --facts <facts-directory>
#
# Shards (K/N, CI's exception-graph matrix): every shard lists the same units
# (units.txt, c_units.txt) and writes only those whose n is K + 1 modulo N,
# under the same names; tools/exception_graph/merge_facts.py joins the N
# directories into the one an unsharded run writes, byte for byte (the .gz
# files carry no name or time: gzip -n). EXCEPTION_FACTS names a prebuilt
# tool, used as it is; without it the tool is built here when stale.
# EXCEPTION_FACTS_FIXTURES=0 skips the fixtures (CI runs them once, before
# the shards).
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
shard="${4:-0/1}"
shard_index="${shard%/*}"
shard_count="${shard#*/}"
case "$shard_index/$shard_count" in
    *[!0-9/]*|/*|*/) echo "run.sh: the shard is K/N, not $shard" >&2; exit 2 ;;
esac
if [ "$shard_count" -lt 1 ] || [ "$shard_index" -ge "$shard_count" ]; then
    echo "run.sh: the shard is K/N with 0 <= K < N, not $shard" >&2
    exit 2
fi
if [ -n "${EXCEPTION_FACTS:-}" ]; then
    tool="$EXCEPTION_FACTS"
    if [ ! -x "$tool" ]; then
        echo "run.sh: EXCEPTION_FACTS names no program: $tool" >&2
        exit 2
    fi
else
    tool="$root/build/exception_graph/exception_facts"
    # Rebuilt when its source or recipe changed (by content: a synced checkout's
    # times say nothing).
    stamp="$(cat "$here/exception_facts.cpp" "$here/build.sh" | cksum | tr -d ' ')"
    if [ ! -x "$tool" ] || [ "$(cat "$tool.stamp" 2>/dev/null || true)" != "$stamp" ]; then
        sh "$here/build.sh" "$(dirname "$tool")"
        printf '%s\n' "$stamp" > "$tool.stamp"
    fi
fi
# The old facts go first: when the fixtures below fail, the script stops
# with no facts, never with an earlier run's facts for the graph check to read.
rm -rf "$facts"
# The tool's regression fixtures (check_fixtures.py: catch (...) handlers,
# dependent types, lambdas, structured bindings, a C unit) before any unit.
if [ "${EXCEPTION_FACTS_FIXTURES:-1}" != 0 ]; then
    python3 -B "$here/check_fixtures.py" --tool "$tool"
fi
mkdir -p "$facts/log"
printf '%s/%s\n' "$shard_index" "$shard_count" > "$facts/shard"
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
# This shard's units: n - 1 = K modulo N.
awk -v index_="$shard_index" -v count="$shard_count" '(NR - 1) % count == index_ { print NR "\t" $0 }' \
    "$facts/units.txt" > "$facts/shard_units.txt"
xargs -r -P "$jobs" -L 1 sh -c '
    out="$3/$4.facts"
    if "$0" -p "$1" --root "$2" --out "$out" "$5" > "$3/log/$4.log" 2>&1 && [ "$(tail -n 1 "$out" 2>/dev/null)" = END ]; then
        gzip -nf "$out"
        rm -f "$3/log/$4.log"
    else
        rm -f "$out"
        printf "%s\t%s\n" "$5" "$(tail -n 3 "$3/log/$4.log" | tr "\n" " ")" >> "$3/failed.txt"
    fi' "$tool" "$build" "$root" "$facts" < "$facts/shard_units.txt"
# failed.txt in units.txt's order, not the order the parallel units ended in,
# so a run's files are the same every time and merge_facts.py's join of the
# shards equals them byte for byte.
if [ -f "$facts/failed.txt" ]; then
    awk -F '\t' 'NR == FNR { order[$0] = FNR; next } { print order[$1] "\t" $0 }' \
        "$facts/units.txt" "$facts/failed.txt" | sort -n -k 1,1 | cut -f 2- > "$facts/failed.sorted"
    mv "$facts/failed.sorted" "$facts/failed.txt"
fi
written="$(ls "$facts"/*.facts.gz 2>/dev/null | wc -l | tr -d ' ')"
listed="$(wc -l < "$facts/shard_units.txt" | tr -d ' ')"
rm -f "$facts/shard_units.txt"
c_count="$(wc -l < "$facts/c_units.txt" | tr -d ' ')"
echo "exception facts, shard $shard: $written of $listed C++ units in $facts; $c_count C units, no edges (c_units.txt)"
if [ "$written" != "$listed" ]; then
    echo "exception facts: $((listed - written)) C++ unit(s) without facts (failed.txt; each tool log under log/):" >&2
    sed 's/^/  /' "$facts/failed.txt" >&2 || true
    exit 1
fi
