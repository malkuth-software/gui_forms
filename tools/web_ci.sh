#!/bin/sh
# The browser build's CI steps (.github/workflows/web.yml, and Plan Paint's
# web job, which runs this script from its pinned GUI.Forms checkout).
# Run from the workspace that holds gui_forms/ (and template_harness/ for
# the native tools):
#
#   sh gui_forms/tools/web_ci.sh emsdk <emsdk-dir>
#       emsdk at the release cmake/emscripten.cmake pins, from the official
#       repository (github.com/emscripten-core/emsdk), installed and
#       activated in <emsdk-dir>, then GUI.Forms' patches to it
#       (tools/emsdk-patches, README there) applied; nothing is done when
#       that release with those patches is there already. The folder is
#       keyed by the patches' content (<emsdk-dir>/.gui-forms-patches/key):
#       a folder holding other patches has them taken out and these put in,
#       and every other step refuses a folder whose key is not this
#       checkout's.
#   sh gui_forms/tools/web_ci.sh host-tools <build-dir>
#       a native build of this checkout's build-time tools (every tool
#       cmake/HostTools.cmake registers, through its gui_forms_host_tools
#       target, and the stx package's stx_fontpack_tool and stx_svg_pack), which a cross build takes
#       through GUI_FORMS_HOST_TOOLS_DIR (cmake/HostTools.cmake). Built with
#       cmake/llvm.cmake, without Skia, a host or the Gallery model.
#   sh gui_forms/tools/web_ci.sh pack <host-tools-dir> <archive.tar>
#       the tools that host-tools build recorded, with the record and the stx
#       package's tools, packed relative to the working directory (the CI's
#       workspace), so a later job unpacks them at the same paths.
#   sh gui_forms/tools/web_ci.sh web <emsdk-dir> <host-tools-dir> <build-dir>
#       GUI.Forms' browser host: the Emscripten configure and the
#       gui_forms_application target.
#   sh gui_forms/tools/web_ci.sh stxlib <emsdk-dir> <work-dir>
#       STXlib's Emscripten family at the commit this checkout links (stx.lock
#       names stx, whose stxlib.lock names STXlib): build, then every test
#       under Node.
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

# The patches' key: the SHA-256 of every patch in tools/emsdk-patches, in
# name order (C collation), concatenated; "none" when there are none.
# cmake/emscripten.cmake computes the same key.
patches_dir="$tools/emsdk-patches"
patch_files() {
    (cd "$patches_dir" && LC_ALL=C ls -1 -- *.patch 2>/dev/null) || true
}
patches_key() {
    files=$(patch_files)
    if [ -z "$files" ]; then
        echo none
        return
    fi
    if command -v sha256sum > /dev/null 2>&1; then
        (cd "$patches_dir" && cat $files | sha256sum | cut -d' ' -f1)
    else
        (cd "$patches_dir" && cat $files | shasum -a 256 | cut -d' ' -f1)
    fi
}

# Takes out the patches <emsdk-dir> records as applied (last first), then
# applies this checkout's in name order, keeping a copy of each, and
# records their key. A patch's paths are relative to upstream/emscripten
# (-p1). Emscripten's cache is cleared, since a patch to system/ changes
# the libraries it holds.
apply_emsdk_patches() {
    root="$1/upstream/emscripten"
    record="$1/.gui-forms-patches"
    if [ -d "$record" ]; then
        for applied in $(cd "$record" && LC_ALL=C ls -1r -- *.patch 2>/dev/null || true); do
            patch -R -s -p1 -d "$root" < "$record/$applied"
        done
        rm -rf "$record"
    fi
    mkdir -p "$record"
    for file in $(patch_files); do
        if ! patch -s -p1 --dry-run -d "$root" < "$patches_dir/$file" > /dev/null; then
            echo "web_ci: tools/emsdk-patches/$file does not apply to $root" >&2
            exit 1
        fi
        patch -s -p1 -d "$root" < "$patches_dir/$file"
        cp "$patches_dir/$file" "$record/$file"
    done
    rm -rf "$1/cache" "$root/cache"
    patches_key > "$record/key"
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
    if [ "$(cat "$EMSDK/.gui-forms-patches/key" 2>/dev/null || echo none)" != "$(patches_key)" ]; then
        echo "web_ci: $EMSDK does not hold this checkout's emsdk patches (run: web_ci.sh emsdk $1)" >&2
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
    key=$(patches_key)
    if [ -f "$target/upstream/emscripten/emscripten-version.txt" ] &&
       grep -q "\"$version" "$target/upstream/emscripten/emscripten-version.txt"; then
        if [ "$(cat "$target/.gui-forms-patches/key" 2>/dev/null || echo none)" = "$key" ]; then
            echo "web_ci: emsdk $version with patches $key is in $target"
            exit 0
        fi
        apply_emsdk_patches "$target"
        echo "web_ci: emsdk $version in $target now carries patches $key"
        exit 0
    fi
    if [ ! -d "$target/.git" ]; then
        git clone --quiet https://github.com/emscripten-core/emsdk.git "$target"
    fi
    git -C "$target" fetch --quiet --tags origin
    git -C "$target" checkout --quiet "$version"
    (cd "$target" && ./emsdk install "$version" && ./emsdk activate "$version")
    # A fresh release holds no patches: nothing to take out.
    rm -rf "$target/.gui-forms-patches"
    apply_emsdk_patches "$target"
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
    # Every tool cmake/HostTools.cmake registers that this build compiles.
    cmake --build "$build" --target gui_forms_host_tools
    # Every tool the record names must be there for a cross build to run it.
    for file in $(sed -n 's/^set(GUI_FORMS_HOST_TOOL_[A-Za-z0-9_]* \[==\[\(.*\)\]==\])$/\1/p' "$build/gui_forms_host_tools.cmake"); do
        if [ ! -x "$file" ]; then
            echo "web_ci: $build records $file, which was not built" >&2
            exit 1
        fi
    done
    # The stx package's tools, which the configure built and installed.
    for tool in stx_fontpack_tool stx_svg_pack; do
        if [ ! -x "$build/stx-package/stx/bin/$tool" ]; then
            echo "web_ci: the stx package in $build has no $tool" >&2
            exit 1
        fi
    done
    ;;
pack)
    # The tools a host-tools build recorded (gui_forms_host_tools.cmake, with
    # absolute paths), the record itself and the stx package's tools, packed
    # relative to the working directory, which must hold the build folder;
    # unpacked in the same directory, the record's paths hold again.
    build=${2:?build directory}
    archive=${3:?archive}
    record="$build/gui_forms_host_tools.cmake"
    here=$(pwd)
    if [ ! -f "$record" ]; then
        echo "web_ci: $build holds no gui_forms_host_tools.cmake (run: web_ci.sh host-tools $build)" >&2
        exit 1
    fi
    # shellcheck disable=SC2046 # one path per line, none with spaces
    set -- "$record" "$build/stx-package/stx/bin" \
        $(sed -n 's/^set(GUI_FORMS_HOST_TOOL_[A-Za-z0-9_]* \[==\[\(.*\)\]==\])$/\1/p' "$record")
    for file in "$@"; do
        case "$file" in
        "$here"/*) ;;
        /*) echo "web_ci: $file is outside $here; pack from the folder that holds the build" >&2; exit 1 ;;
        esac
    done
    tar -cf "$archive" $(for file in "$@"; do printf '%s\n' "${file#"$here"/}"; done)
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
    # Each entry within the one-minute budget.
    ctest --test-dir "$work/build" -j "$jobs" --timeout 60 --output-on-failure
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
    echo "usage: web_ci.sh emsdk|host-tools|pack|web|stxlib|paint ... (see the script's header)" >&2
    exit 2
    ;;
esac
