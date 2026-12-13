#!/bin/bash
# Run from the source root with an existing M4 Ninja build of this tree.
set -eu
export PATH="/opt/homebrew/bin:$PATH"
export SDKROOT="$(xcrun --show-sdk-path)"
export LLVM_CONFIG="${LLVM_CONFIG:-/opt/homebrew/opt/llvm/bin/llvm-config}"
out="$PWD/.build/host-audit"
mkdir -p "$out"
# The extractor changes to each command's directory before opening its
# output. Absolute paths are essential, including for the facts directory.
rules=$(ninja -C "$1/build" -t rules | grep -E '^(OBJCXX|CXX)_COMPILER__')
ninja -C "$1/build" -t compdb -x $rules > "$out/all.json"
cp "$out/all.json" "$out/compile_commands.json"
python3 -B tools/host_audit/affinity.py "$out"
sh tools/exception_graph/build.sh "$out"
export EXCEPTION_FACTS="$out/exception_facts"
# Only the synthetic fixture lacks a compile command with libc++ headers.
CPLUS_INCLUDE_PATH="$SDKROOT/usr/include/c++/v1" python3 -B tools/exception_graph/check_fixtures.py --tool "$EXCEPTION_FACTS"
EXCEPTION_FACTS_FIXTURES=0 sh tools/exception_graph/run.sh "$out" "$out/all-facts" 7
python3 -B tools/host_audit/report.py "$out/all-facts"
