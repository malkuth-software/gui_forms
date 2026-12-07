#!/bin/sh
# Builds exception_facts against LLVM 23: Homebrew's llvm@23 on macOS (the M4),
# or the llvm-config on PATH (on Linux CI, LLVM's release archive of the pinned
# release at /usr/lib/llvm-23: template_harness harness/linux_llvm.py). That
# archive has no shared libLLVM; its libclang-cpp carries the LLVM it uses,
# so -lLLVM is passed only when the library is there. Usage:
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
llvm_library=""
if ls "$libdir"/libLLVM.* "$libdir"/libLLVM-[0-9]* >/dev/null 2>&1; then
    llvm_library="-lLLVM"
fi
"$bindir/clang++" -std=c++17 -O2 -fno-rtti -Wno-deprecated-declarations \
    -DEXCEPTION_FACTS_RESOURCE_DIR="\"$resource\"" \
    $("$llvm_config" --cxxflags | sed 's/-std=[^ ]*//; s/-fno-exceptions//') \
    "$here/exception_facts.cpp" -o "$out/exception_facts" \
    -L"$libdir" -lclang-cpp $llvm_library -Wl,-rpath,"$libdir"
echo "built $out/exception_facts"
