#!/bin/bash
set -eu
export PATH=/opt/homebrew/opt/llvm@22/bin:/opt/homebrew/bin:$PATH
export GUI_FORMS_LLVM_RUNTIME="$HOME/Developer/work/toolchain/llvm-22.1.8-macos14"
base=/Volumes/Storage/gui_forms_integration
source=examples/bridge_touch
b=$PWD/.build/bridge-touch
mkdir -p "$b"
mac() {
    sdk=$base/ck-sdk/gui-forms-sdk
    cmake -S "$source" -DHELM_WAVESHARE=ON -B "$b/mac" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$sdk" -DCMAKE_TOOLCHAIN_FILE="$sdk/lib/cmake/GUIForms/llvm22.cmake"
    cmake --build "$b/mac" --parallel 4
    (cd "$b/mac" && ./bridge-touch --check)
}
win() {
    sdk=$base/r2/.build/windows-x64/sdk
    own=$base/cache/own-runtime
    cmake -S "$source" -B "$b/win" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$sdk" -DGUIForms_DIR="$sdk/lib/cmake/GUIForms" \
      -DCMAKE_TOOLCHAIN_FILE="$own/gui-forms-cross.cmake" -DGUI_FORMS_MSVC_RUNTIME=OWN \
      -DGUI_FORMS_OWN_RUNTIME_SOURCE="$own/stxlib" -DGUI_FORMS_OWN_RUNTIME_PREFIX="$own/own-runtime" -DGUI_FORMS_LIBCXX_PREFIX="$own/libcxx"
    cmake --build "$b/win" --parallel 4
}
case "$1" in
  mac) mac ;;
  win) win ;;
  both) mac & pid=$!; win; wait "$pid" ;;
esac
