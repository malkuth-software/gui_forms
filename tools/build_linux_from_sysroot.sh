#!/bin/sh
# Builds STXlib, GUI.Forms with its X11 surface and the devkit's two Gallery
# programs, GUI.Forms Controls and GUI.Forms Graphics, for glibc Linux from a sysroot, on a Mac or a Linux machine: the counterpart of
# build_macos_from_linux.sh. Nothing is read from the machine it runs on, so
# two machines with the same inputs can be compared byte for byte.
#
# Usage:
#   tools/build_linux_from_sysroot.sh [x64|arm64]     (default: x64)
#
# Environment:
#   STXLIB_SOURCE     an STXlib checkout (required)
#   DEVKIT_SOURCE     a gui_forms_devkit checkout with its harness (required)
#   GUI_FORMS_LINUX_SYSROOT   the target's sysroot (required;
#                     template_harness harness/linux_sysroot.py writes one)
#   GUI_FORMS_LLVM_RUNTIME    the target's libc++ prefix (required;
#                     template_harness harness/build_linux_runtimes.py)
#   GUI_FORMS_HOST_TOOLS_DIR  a native build of this commit (required: its
#                     form compilers, icons, font packs and theme check run)
#   LLVM_BIN          LLVM 23.1.7's bin directory (default: clang's on PATH)
#   WORK              the work folder (default .build/linux-from-sysroot)
#   JOBS              parallel jobs (default 8)
#
# template_harness is the checkout beside this one. Each step is logged under
# $WORK/logs; the first failure stops the script.
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
: "${STXLIB_SOURCE:?set STXLIB_SOURCE to an STXlib checkout}"
: "${DEVKIT_SOURCE:?set DEVKIT_SOURCE to a gui_forms_devkit checkout}"
: "${GUI_FORMS_LINUX_SYSROOT:?set GUI_FORMS_LINUX_SYSROOT to the sysroot}"
: "${GUI_FORMS_LLVM_RUNTIME:?set GUI_FORMS_LLVM_RUNTIME to the runtime for the target}"
: "${GUI_FORMS_HOST_TOOLS_DIR:?set GUI_FORMS_HOST_TOOLS_DIR to a native build of this commit}"
STXLIB_SOURCE=$(cd "$STXLIB_SOURCE" && pwd)
DEVKIT_SOURCE=$(cd "$DEVKIT_SOURCE" && pwd)
GUI_FORMS_LINUX_TARGET=${1:-x64}
WORK=${WORK:-$root/.build/linux-from-sysroot}
JOBS=${JOBS:-8}
if [ -n "${LLVM_BIN:-}" ]; then PATH="$LLVM_BIN:$PATH"; fi
export PATH GUI_FORMS_LINUX_TARGET GUI_FORMS_LINUX_SYSROOT GUI_FORMS_LLVM_RUNTIME GUI_FORMS_HOST_TOOLS_DIR
base=$WORK/$GUI_FORMS_LINUX_TARGET
sdk=$base/gui-forms-sdk
mkdir -p "$WORK/logs"
WORK=$(cd "$WORK" && pwd)
. "$root/tools/cross_path_maps.sh"
map_paths

step() {
    name=$GUI_FORMS_LINUX_TARGET-$1; shift
    echo "== $name"
    if ! "$@" > "$WORK/logs/$name.log" 2>&1; then
        tail -40 "$WORK/logs/$name.log"
        echo "build_linux_from_sysroot: $name failed (log $WORK/logs/$name.log)" >&2
        exit 1
    fi
}

step gui-forms-configure cmake -S "$root" -B "$base/gui_forms" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$root/cmake/llvm-linux.cmake" -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_LIBDIR=lib -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DCMAKE_INSTALL_PREFIX="$sdk" \
    -DGUI_FORMS_LINUX_TARGET="$GUI_FORMS_LINUX_TARGET" -DGUI_FORMS_LINUX_SYSROOT="$GUI_FORMS_LINUX_SYSROOT" \
    -DGUI_FORMS_ENABLE_LINUX_HOST=ON -DGUI_FORMS_ENABLE_SKIA=ON -DGUI_FORMS_HOST_TOOLS_DIR="$GUI_FORMS_HOST_TOOLS_DIR" \
    -DFETCHCONTENT_SOURCE_DIR_STXLIB="$STXLIB_SOURCE" -DGUI_FORMS_STX_PACKAGE_DIR="$base/stx-package"
step gui-forms-build cmake --build "$base/gui_forms" --parallel "$JOBS"
step gui-forms-install cmake --install "$base/gui_forms"
step devkit-configure cmake -S "$DEVKIT_SOURCE" -B "$base/devkit" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$root/cmake/llvm-linux.cmake" -DCMAKE_BUILD_TYPE=Release \
    -DGUI_FORMS_LINUX_TARGET="$GUI_FORMS_LINUX_TARGET" -DGUI_FORMS_LINUX_SYSROOT="$GUI_FORMS_LINUX_SYSROOT" \
    -DCMAKE_PREFIX_PATH="$sdk" -DGUI_FORMS_DEVKIT_SDK="$sdk" -DGUI_FORMS_DEVKIT_ALLOW_FULL_BUILD=ON \
    -DGUI_FORMS_DEVKIT_BUILD_POCKET_REFERENCE=OFF -DGUI_FORMS_DEVKIT_BUILD_TESTS=OFF \
    -DGUI_FORMS_HOST_TOOLS_DIR="$GUI_FORMS_HOST_TOOLS_DIR"
step gallery-build cmake --build "$base/devkit" --parallel "$JOBS" \
    --target gui_forms_controls_program_linux gui_forms_graphics_program_linux
find "$base/devkit" -maxdepth 3 \( -name "gui-forms-controls" -o -name "gui-forms-graphics" \) -type f -perm -100
