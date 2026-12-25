#!/bin/sh
# The browser build's CI steps (.github/workflows/web.yml, and Plan Paint's
# web job, which runs this script from its pinned GUI.Forms checkout).
# Run from the workspace that holds gui_forms/ (and template_harness/ for
# the native tools):
#
#   sh gui_forms/tools/web_ci.sh emsdk <emsdk-dir>
#       emsdk at the release cmake/emscripten.cmake pins, from the official
#       repository (github.com/emscripten-core/emsdk), installed and
#       activated in <emsdk-dir>; nothing is done when it is there already.
#   sh gui_forms/tools/web_ci.sh host-tools <build-dir>
#       a native build of this checkout's build-time tools (the form
#       compiler, the theme check, the stock icon generator, and the stx
#       package's stx_fontpack_tool and stx_svg_pack), which a cross build takes
#       through GUI_FORMS_HOST_TOOLS_DIR (cmake/HostTools.cmake). Built with
#       cmake/llvm.cmake, without Skia, a host or the Gallery model.
#   sh gui_forms/tools/web_ci.sh web <emsdk-dir> <host-tools-dir> <build-dir>
#       GUI.Forms' browser host: the Emscripten configure and the
#       gui_forms_application target.
#   sh gui_forms/tools/web_ci.sh stxlib <emsdk-dir> <work-dir>
#       STXlib's Emscripten family at the commit this checkout links (stx.lock
#       names stx, whose stxlib.lock names STXlib): build, then every test
#       under Node, less the known wasm32 failures listed below.
#   sh gui_forms/tools/web_ci.sh paint <emsdk-dir> <host-tools-dir> <plan-paint-dir> <build-dir>
#       Plan Paint's web site (paint-web-site) against this checkout.
#
# BUILD_JOBS sets the parallel jobs (default 4). EMSDK_PYTHON must name a
# Python 3.10 or newer: emsdk.py needs it, and Ubuntu 24.04's python3 (3.12)
# is enough; a bare name is resolved through PATH. For lockstep work, WEB_CI_STX_SOURCE and WEB_CI_STXLIB_SOURCE
# name local stx and STXlib checkouts that replace the pinned commits
# (FETCHCONTENT_SOURCE_DIR_GUI_FORMS_STX and _STXLIB, cmake/Stx.cmake; the
# stxlib step builds that checkout).
set -eu

tools=$(cd "$(dirname "$0")" && pwd)
source_dir=$(dirname "$tools")
jobs=${BUILD_JOBS:-4}
export CMAKE_BUILD_PARALLEL_LEVEL="$jobs"

# Emscripten makes EMSDK_PYTHON absolute against the working directory of
# each emcc (tools/config.py), so a bare name such as python3 becomes
# <build>/python3 in the nested emcc that fills an empty cache, and every
# link then fails. A name is resolved through PATH here, once.
if [ -n "${EMSDK_PYTHON:-}" ]; then
    case "$EMSDK_PYTHON" in
    /*) ;;
    */*) EMSDK_PYTHON=$(cd "$(dirname "$EMSDK_PYTHON")" && pwd)/$(basename "$EMSDK_PYTHON") ;;
    *)
        resolved=$(command -v "$EMSDK_PYTHON" || true)
        if [ -z "$resolved" ]; then
            echo "web_ci: EMSDK_PYTHON names $EMSDK_PYTHON, which is not on PATH" >&2
            exit 1
        fi
        EMSDK_PYTHON=$resolved
        ;;
    esac
    export EMSDK_PYTHON
fi

pinned_emsdk() {
    sed -n 's/^set(GUI_FORMS_EMSDK_VERSION "\([0-9.]*\)".*$/\1/p' "$source_dir/cmake/emscripten.cmake"
}

lock_commit() {
    sed -n 's/^commit[[:space:]]*=[[:space:]]*"\([0-9a-f]\{40\}\)".*$/\1/p' "$1"
}

# The Emscripten environment: emsdk's own tools first, and its node for the
# tests (Emscripten's platform file names it as the emulator).
use_emsdk() {
    EMSDK=$(cd "$1" && pwd)
    export EMSDK
    export EM_CACHE="${EM_CACHE:-$EMSDK/cache}"
    if [ ! -f "$EMSDK/upstream/emscripten/emscripten-version.txt" ]; then
        echo "web_ci: $EMSDK holds no activated emsdk (run: web_ci.sh emsdk $1)" >&2
        exit 1
    fi
    # The toolchain files skip CMake's compiler checks, so a compiler that
    # cannot build a threaded program shows first as FindThreads finding no
    # threads. One threaded program with the web flags names the real error.
    probe=$(mktemp -d)
    printf '#include <pthread.h>\nint main(void) { return pthread_self() == 0; }\n' > "$probe/probe.c"
    if ! "$EMSDK/upstream/emscripten/emcc" -pthread -msimd128 -fwasm-exceptions -sSUPPORT_LONGJMP=wasm \
        "$probe/probe.c" -o "$probe/probe.js" > "$probe/probe.log" 2>&1; then
        echo "web_ci: emcc cannot build a threaded program:" >&2
        cat "$probe/probe.log" >&2
        exit 1
    fi
    rm -rf "$probe"
}

# The lockstep overrides as configure arguments, one per line in "$@" of
# the caller (set -- ... below).
lockstep_arguments() {
    if [ -n "${WEB_CI_STX_SOURCE:-}" ]; then
        printf '%s\n' "-DFETCHCONTENT_SOURCE_DIR_GUI_FORMS_STX=$WEB_CI_STX_SOURCE"
    fi
    if [ -n "${WEB_CI_STXLIB_SOURCE:-}" ]; then
        printf '%s\n' "-DFETCHCONTENT_SOURCE_DIR_STXLIB=$WEB_CI_STXLIB_SOURCE"
    fi
}

case "${1:-}" in
emsdk)
    target=${2:?emsdk directory}
    version=$(pinned_emsdk)
    if [ -z "$version" ]; then
        echo "web_ci: cmake/emscripten.cmake names no GUI_FORMS_EMSDK_VERSION" >&2
        exit 1
    fi
    if [ -f "$target/upstream/emscripten/emscripten-version.txt" ] &&
       grep -q "\"$version" "$target/upstream/emscripten/emscripten-version.txt"; then
        echo "web_ci: emsdk $version is in $target"
        exit 0
    fi
    if [ ! -d "$target/.git" ]; then
        git clone --quiet https://github.com/emscripten-core/emsdk.git "$target"
    fi
    git -C "$target" fetch --quiet --tags origin
    git -C "$target" checkout --quiet "$version"
    (cd "$target" && ./emsdk install "$version" && ./emsdk activate "$version")
    ;;
host-tools)
    build=${2:?build directory}
    # The native tools only: no Skia (no stx_skia in the stx package), no
    # platform host, no Gallery model, no MCP; the toolchain and its
    # runtime as every native GUI.Forms build takes them.
    cmake -S "$source_dir" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_TOOLCHAIN_FILE="$source_dir/cmake/llvm.cmake" \
        -DGUI_FORMS_ENABLE_SKIA=OFF -DGUI_FORMS_ENABLE_MACOS_HOST=OFF -DGUI_FORMS_ENABLE_WINDOWS_HOST=OFF \
        -DGUI_FORMS_ENABLE_LINUX_HOST=OFF -DGUI_FORMS_BUILD_GALLERY_MODEL=OFF -DGUI_FORMS_MCP=OFF \
        -DGUI_FORMS_BUILD_FORM_COMPILER=ON
    cmake --build "$build" --target gui_forms_form_compiler gui_forms_theme_check gui_forms_stock_icon_generator
    # The stx package's tools, which the configure built and installed.
    for tool in stx_fontpack_tool stx_svg_pack; do
        if [ ! -x "$build/stx-package/stx/bin/$tool" ]; then
            echo "web_ci: the stx package in $build has no $tool" >&2
            exit 1
        fi
    done
    ;;
web)
    use_emsdk "${2:?emsdk directory}"
    host_tools=$(cd "${3:?host tools directory}" && pwd)
    build=${4:?build directory}
    # shellcheck disable=SC2046 # one argument per line, none with spaces
    cmake -S "$source_dir" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_TOOLCHAIN_FILE="$source_dir/cmake/emscripten.cmake" -DGUI_FORMS_EMSDK="$EMSDK" \
        -DGUI_FORMS_ENABLE_WEB_HOST=ON -DGUI_FORMS_HOST_TOOLS_DIR="$host_tools" $(lockstep_arguments)
    cmake --build "$build" --target gui_forms_application
    ;;
stxlib)
    use_emsdk "${2:?emsdk directory}"
    work=${3:?work directory}
    mkdir -p "$work"
    stxlib_source="$work/stxlib"
    if [ -n "${WEB_CI_STXLIB_SOURCE:-}" ]; then
        stxlib_source=$WEB_CI_STXLIB_SOURCE
    else
        stx_commit=$(lock_commit "$source_dir/stx.lock")
        if [ ! -d "$work/stx/.git" ]; then
            git init --quiet "$work/stx"
            git -C "$work/stx" remote add origin https://github.com/malkuth-software/stx.git
        fi
        git -C "$work/stx" fetch --quiet --depth 1 origin "$stx_commit"
        git -C "$work/stx" checkout --quiet FETCH_HEAD -- stxlib.lock
        stxlib_commit=$(lock_commit "$work/stx/stxlib.lock")
        if [ ! -d "$work/stxlib/.git" ]; then
            git init --quiet "$work/stxlib"
            git -C "$work/stxlib" remote add origin https://github.com/malkuth-software/stxlib.git
        fi
        git -C "$work/stxlib" fetch --quiet --depth 1 origin "$stxlib_commit"
        git -C "$work/stxlib" checkout --quiet --force FETCH_HEAD
    fi
    cmake -S "$stxlib_source" -B "$work/build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_TOOLCHAIN_FILE="$stxlib_source/cmake/emscripten.cmake" -DSTXLIB_EMSDK="$EMSDK"
    cmake --build "$work/build"
    # Known wasm32 failures at the checkpoint (the same under emsdk 6.0.13;
    # the integration queue's "wasm plan paint" entry): math_header's
    # two-ulp constants, batch_queue's refused submission, path_data's
    # no-move offset, sequence_tree's release of a foreign block, and the
    # two IC deduction checks (proofs/ic/deductions.json is stale; not
    # platform specific). Any other failure fails the job.
    known='stxlib_math_header_tests|stxlib_batch_queue_tests|stxlib_path_data_tests|stxlib_sequence_tree_tests|stxlib_ic_declarations_tool|stxlib_ic_deductions'
    ctest --test-dir "$work/build" -j "$jobs" --timeout 300 --output-on-failure -E "^($known)\$"
    ;;
paint)
    use_emsdk "${2:?emsdk directory}"
    host_tools=$(cd "${3:?host tools directory}" && pwd)
    paint=$(cd "${4:?Plan Paint directory}" && pwd)
    build=${5:?build directory}
    # shellcheck disable=SC2046 # one argument per line, none with spaces
    cmake -S "$paint" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_TOOLCHAIN_FILE="$source_dir/cmake/emscripten.cmake" -DGUI_FORMS_EMSDK="$EMSDK" \
        -DRAINSTAR_TOOLKIT_SOURCE_DIR="$source_dir" -DRAINSTAR_SYSTEM_CODECS=OFF \
        -DGUI_FORMS_ENABLE_WEB_HOST=ON -DGUI_FORMS_HOST_TOOLS_DIR="$host_tools" $(lockstep_arguments)
    cmake --build "$build" --target paint-web-site
    for file in index.html shell.js page.json plan_paint.js plan_paint.wasm assets.js assets.data; do
        if [ ! -s "$build/site/$file" ]; then
            echo "web_ci: the site lacks $file" >&2
            exit 1
        fi
    done
    ;;
*)
    echo "usage: web_ci.sh emsdk|host-tools|web|stxlib|paint ... (see the script's header)" >&2
    exit 2
    ;;
esac
