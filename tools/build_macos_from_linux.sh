#!/bin/sh
# Builds STXlib, GUI.Forms with its macOS surface and the devkit's two
# Gallery programs, GUI.Forms Controls and GUI.Forms Graphics, for
# macOS 14.0, arm64 and x86_64, on Linux (the NUC), Windows or a Mac, with LLVM's
# tools and no Apple SDK: STXlib's generated macOS declarations and link by
# name (STXlib cmake/macos-from-linux.cmake, tools/macos_api,
# docs/building/compile-anywhere.md). The result is the two app bundles
# per architecture, and the facts programs a Mac runs to compare the
# generated declarations with its SDK (STXlib tools/macos_api/facts_check.sh).
#
# Usage:
#   tools/build_macos_from_linux.sh [arm64] [x86_64]     (default: both)
#
# Environment:
#   STXLIB_SOURCE     an STXlib checkout with src/hosted/macos/api generated (required)
#   DEVKIT_SOURCE     a gui_forms_devkit checkout with its harness (required)
#   LLVM_SRC          llvm-project 23.1.7 source root (required: the runtimes)
#   STXMAC_LLVM_BIN   LLVM 23.1.7's bin directory with ld64.lld (default: clang's on PATH)
#   GUI_FORMS_LLVM_RUNTIME  the host's runtime for the native host-tools build
#                     (cmake/llvm.cmake), unless GUI_FORMS_HOST_TOOLS_DIR is given
#   GUI_FORMS_HOST_TOOLS_DIR  a native build of this commit (default: built here)
#   WORK              the work folder (default .build/macos-from-linux)
#   JOBS              parallel jobs (default 8)
#
# Steps, each logged under $WORK/logs; the first failure stops the script:
#   1. the native host tools (form compilers, stock icons, font packs, theme check);
#   2. per architecture: the runtimes (STXlib tools/macos_runtimes), GUI.Forms
#      (with the stx package and STXlib) built and installed, the devkit's
#      two Gallery programs against that install, and the facts program.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/.." && pwd)
: "${STXLIB_SOURCE:?set STXLIB_SOURCE to an STXlib checkout with src/hosted/macos/api}"
: "${DEVKIT_SOURCE:?set DEVKIT_SOURCE to a gui_forms_devkit checkout}"
: "${LLVM_SRC:?set LLVM_SRC to the llvm-project 23.1.7 source root}"
STXLIB_SOURCE=$(cd "$STXLIB_SOURCE" && pwd)
DEVKIT_SOURCE=$(cd "$DEVKIT_SOURCE" && pwd)
WORK=${WORK:-$root/.build/macos-from-linux}
JOBS=${JOBS:-8}
STXMAC_LLVM_BIN=${STXMAC_LLVM_BIN:-$(dirname "$(command -v clang)")}
export STXLIB_SOURCE STXMAC_LLVM_BIN LLVM_SRC JOBS
mkdir -p "$WORK/logs"
WORK=$(cd "$WORK" && pwd)
architectures=${*:-arm64 x86_64}

step() {
    name=$1; shift
    echo "== $name"
    if ! "$@" > "$WORK/logs/$name.log" 2>&1; then
        tail -40 "$WORK/logs/$name.log"
        echo "build_macos_from_linux: $name failed (log $WORK/logs/$name.log)" >&2
        exit 1
    fi
}

# Apple's tool names, for the steps that call them by name (CMake's bundle
# fix-up, cmake/CheckSystemImports.cmake): LLVM's equivalents.
tools=$WORK/tools
mkdir -p "$tools"
for pair in otool:llvm-objdump install_name_tool:llvm-objcopy strip:llvm-strip \
        nm:llvm-nm ar:llvm-ar ranlib:llvm-ranlib; do
    ln -sf "$STXMAC_LLVM_BIN/${pair#*:}" "$tools/${pair%%:*}"
done
export PATH="$tools:$PATH"

# 1. The host tools: a native build of this commit (cmake/HostTools.cmake).
if [ -z "${GUI_FORMS_HOST_TOOLS_DIR:-}" ]; then
    GUI_FORMS_HOST_TOOLS_DIR=$WORK/host
    step host-configure cmake -S "$root" -B "$GUI_FORMS_HOST_TOOLS_DIR" -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE="$root/cmake/llvm.cmake" -DCMAKE_BUILD_TYPE=Release \
        -DFETCHCONTENT_SOURCE_DIR_STXLIB="$STXLIB_SOURCE"
    step host-build cmake --build "$GUI_FORMS_HOST_TOOLS_DIR" --parallel "$JOBS" --target \
        gui_forms_stock_icon_generator gui_forms_form_compiler gui_forms_form_compiler_lab gui_forms_theme_check \
        gui_forms_icon_tool gui_forms_helpbook_compiler
fi
export GUI_FORMS_HOST_TOOLS_DIR
. "$root/tools/cross_path_maps.sh"
map_paths

for arch in $architectures; do
    case "$arch" in arm64|x86_64) ;; *) echo "build_macos_from_linux: arm64 or x86_64, not $arch" >&2; exit 2 ;; esac
    base=$WORK/$arch
    runtimes=$base/runtimes
    sdk=$base/gui-forms-sdk
    export STXMAC_ARCH="$arch"

    # 2a. libc++, libc++abi, libunwind and the builtins, against the generated declarations.
    step "$arch-runtimes" env BUILD_DIR="$base/runtimes-tree" PREFIX="$runtimes" \
        "$STXLIB_SOURCE/tools/macos_runtimes/build_runtimes.sh"
    export STXMAC_RUNTIMES_PREFIX="$runtimes"

    # 2b. GUI.Forms, with the stx package and STXlib it builds, installed as an SDK.
    step "$arch-gui-forms-configure" cmake --preset "macos-$arch-from-linux" -S "$root" -B "$base/gui_forms" \
        -DCMAKE_INSTALL_PREFIX="$sdk" \
        -DGUI_FORMS_STX_PACKAGE_DIR="$base/stx-package"
    step "$arch-gui-forms-build" cmake --build "$base/gui_forms" --parallel "$JOBS"
    step "$arch-gui-forms-install" cmake --install "$base/gui_forms"

    # 2c. The devkit's two Gallery programs against that SDK.
    step "$arch-devkit-configure" cmake -S "$DEVKIT_SOURCE" -B "$base/devkit" -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE="$STXLIB_SOURCE/cmake/macos-from-linux.cmake" -DCMAKE_BUILD_TYPE=Release \
        -DSTXMAC_ARCH="$arch" -DSTXMAC_RUNTIMES_PREFIX="$runtimes" -DSTXMAC_FIND_ROOTS="$sdk" \
        -DCMAKE_PREFIX_PATH="$sdk" -DGUI_FORMS_DEVKIT_SDK="$sdk" -DGUI_FORMS_DEVKIT_ALLOW_FULL_BUILD=ON \
        -DGUI_FORMS_DEVKIT_BUILD_POCKET_REFERENCE=OFF -DGUI_FORMS_DEVKIT_BUILD_TESTS=OFF \
        -DGUI_FORMS_HOST_TOOLS_DIR="$GUI_FORMS_HOST_TOOLS_DIR"
    step "$arch-gallery-build" cmake --build "$base/devkit" --parallel "$JOBS" \
        --target gui_forms_controls_program gui_forms_graphics_program

    # 2d. The facts program, run on a Mac against that Mac's SDK's output.
    step "$arch-facts" "$STXLIB_SOURCE/tools/macos_api/facts_check.sh" cross "$arch" "$base/facts_check"

    for program in "GUI.Forms Controls" "GUI.Forms Graphics"; do
        bundle=$(find "$base/devkit" -maxdepth 3 -name "$program.app" -type d | head -1)
        echo "$arch: $bundle"
    done
    echo "$arch: $base/facts_check"
done
