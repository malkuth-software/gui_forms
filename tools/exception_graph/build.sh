#!/bin/sh
# Builds exception_facts against LLVM 23: Homebrew's llvm@23 on macOS (the M4),
# or the llvm-config on PATH (CI's apt.llvm.org llvm-23). Usage:
#   sh tools/exception_graph/build.sh [output-directory]
set -eu
here="$(cd "$(dirname "$0")" && pwd)"
if [ -x /opt/homebrew/opt/llvm@23/bin/llvm-config ]; then
    llvm_config=/opt/homebrew/opt/llvm@23/bin/llvm-config
else
    llvm_config="${LLVM_CONFIG:-llvm-config}"
fi
bindir="$("$llvm_config" --bindir)"
libdir="$("$llvm_config" --libdir)"
out="${1:-$here/../../build/exception_graph}"
mkdir -p "$out"
# The Clang headers of this LLVM, baked in: libtooling would look for them
# beside the tool's own binary and find none (every unit failed that way).
resource="$("$bindir/clang" -print-resource-dir)"
"$bindir/clang++" -std=c++17 -O2 -fno-rtti -Wno-deprecated-declarations \
    -DEXCEPTION_FACTS_RESOURCE_DIR="\"$resource\"" \
    $("$llvm_config" --cxxflags | sed 's/-std=[^ ]*//; s/-fno-exceptions//') \
    "$here/exception_facts.cpp" -o "$out/exception_facts" \
    -L"$libdir" -lclang-cpp -lLLVM -Wl,-rpath,"$libdir"
echo "built $out/exception_facts"
