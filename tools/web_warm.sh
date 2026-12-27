#!/bin/sh
# An app's web site from a kept ("warm") tree: emsdk, the native build-time
# tools and the app's build folder stay on disk, keyed by the GUI.Forms
# commit, so a second build compiles only what changed. docs/build-on/web.md.
#
#   sh gui_forms/tools/web_warm.sh <app-dir> [target]
#
# <app-dir> is an app that takes GUI.Forms through RAINSTAR_TOOLKIT_SOURCE_DIR
# (cmake/GUIFormsFrontend.cmake in Plan Paint); this checkout is the GUI.Forms
# it builds with. [target] is the app's site target (default paint-web-site).
# The site is written to <root>/apps/<app>/<key>/site, and its path is the
# last line printed.
#
# WEB_WARM_ROOT is the kept tree (default $HOME/webwarm). Under it:
#   emsdk-<version>/          emsdk at the release cmake/emscripten.cmake pins,
#                             with its system-library cache
#   host-tools/<key>/         the native tools (web_ci.sh host-tools)
#   apps/<app>/<key>/         the app's Emscripten build folder
#   ccache/                   the compiler cache both builds share
#   llvm-runtime/             the static LLVM runtime of the native tools
#                             (WEB_WARM_LLVM_RUNTIME names another)
# <key> is this checkout's commit (12 digits), with the stx commit appended
# when WEB_CI_STX_SOURCE replaces the pinned stx. A commit that moves gets
# new folders; the cache makes their first build cheaper.
#
# The native tools need LLVM 23.1.7. Where the host's clang is another
# release, they are built in the container image WEB_WARM_IMAGE (default
# localhost/gf-dev:24.04, the NUC's build image), with WEB_WARM_CPUS CPUs
# (default 4). BUILD_JOBS (default 4) and WEB_CI_STX_SOURCE, WEB_CI_STXLIB_SOURCE
# are passed to tools/web_ci.sh.
set -eu

tools=$(cd "$(dirname "$0")" && pwd)
source_dir=$(dirname "$tools")
app=$(cd "${1:?usage: web_warm.sh <app-dir> [target]}" && pwd)
target=${2:-paint-web-site}
root=${WEB_WARM_ROOT:-$HOME/webwarm}
image=${WEB_WARM_IMAGE:-localhost/gf-dev:24.04}
cpus=${WEB_WARM_CPUS:-4}
export BUILD_JOBS="${BUILD_JOBS:-4}"
mkdir -p "$root"
root=$(cd "$root" && pwd)

if [ -n "$(git -C "$source_dir" status --porcelain --untracked-files=no)" ]; then
    echo "web_warm: $source_dir has uncommitted changes; the kept tree is keyed by commit" >&2
    exit 1
fi
key=$(git -C "$source_dir" rev-parse --short=12 HEAD)
if [ -n "${WEB_CI_STX_SOURCE:-}" ]; then
    key="$key-stx$(git -C "$WEB_CI_STX_SOURCE" rev-parse --short=12 HEAD)"
fi
version=$(sed -n 's/^set(GUI_FORMS_EMSDK_VERSION "\([0-9.]*\)".*$/\1/p' "$source_dir/cmake/emscripten.cmake")
emsdk="$root/emsdk-$version"
host_tools="$root/host-tools/$key"
build="$root/apps/$(basename "$app")/$key"
runtime=${WEB_WARM_LLVM_RUNTIME:-$root/llvm-runtime/llvm-23.1.7-linux-$(uname -m)-glibc}
export CCACHE_DIR="$root/ccache"
# Paths under the root are hashed relative to the build folder, so folders
# of the same depth (host-tools/<key>, apps/<app>/<key>) share their hits.
export CCACHE_BASEDIR="$root"
export CCACHE_NOHASHDIR=1
export CCACHE_MAXSIZE="${CCACHE_MAXSIZE:-30G}"
mkdir -p "$CCACHE_DIR" "$root/host-tools" "$(dirname "$build")"

clock() { date +%s; }
started=$(clock)

# 1. emsdk, once per release.
EMSDK_PYTHON=${EMSDK_PYTHON:-$(command -v python3)}
export EMSDK_PYTHON
sh "$tools/web_ci.sh" emsdk "$emsdk" > "$root/emsdk-$version.log" 2>&1 ||
    { cat "$root/emsdk-$version.log" >&2; exit 1; }

# 2. The native tools, once per key.
if [ ! -f "$host_tools/gui_forms_host_tools.cmake" ]; then
    host_clang=$(clang --version 2>/dev/null | sed -n '1s/.*clang version \([0-9.]*\).*/\1/p' || true)
    if [ ! -f "$runtime/lib/libc++.a" ]; then
        echo "web_warm: $runtime holds no static LLVM runtime; build it with" >&2
        echo "  template_harness/harness/build_linux_runtimes.py --prefix $runtime" >&2
        exit 1
    fi
    set -- -e BUILD_JOBS -e GUI_FORMS_LLVM_RUNTIME="$runtime" -e CC=clang -e CXX=clang++ \
        -e CCACHE_DIR -e CCACHE_BASEDIR -e CCACHE_NOHASHDIR -e CCACHE_MAXSIZE \
        -e CMAKE_C_COMPILER_LAUNCHER=ccache -e CMAKE_CXX_COMPILER_LAUNCHER=ccache
    if [ -n "${WEB_CI_STX_SOURCE:-}" ]; then set -- "$@" -e WEB_CI_STX_SOURCE; fi
    if [ -n "${WEB_CI_STXLIB_SOURCE:-}" ]; then set -- "$@" -e WEB_CI_STXLIB_SOURCE; fi
    if [ "$host_clang" = "23.1.7" ]; then
        GUI_FORMS_LLVM_RUNTIME=$runtime CC=clang CXX=clang++ \
            CMAKE_C_COMPILER_LAUNCHER=ccache CMAKE_CXX_COMPILER_LAUNCHER=ccache \
            sh "$tools/web_ci.sh" host-tools "$host_tools"
    else
        # The same paths inside the container, so the tools and the caches
        # it writes are usable outside it.
        for mount in "$root" "$source_dir" ${WEB_CI_STX_SOURCE:+"$WEB_CI_STX_SOURCE"} \
                     ${WEB_CI_STXLIB_SOURCE:+"$WEB_CI_STXLIB_SOURCE"}; do
            set -- "$@" -v "$mount:$mount"
        done
        podman run --rm --userns=keep-id:uid=1001,gid=1001 --cpus "$cpus" "$@" -w "$source_dir" "$image" \
            sh tools/web_ci.sh host-tools "$host_tools"
    fi
fi
tools_done=$(clock)

# 3. The app, in its kept folder: configured until a configure has finished
# (build.ninja), then built again in place.
if [ ! -f "$build/build.ninja" ]; then
    set --
    if [ -n "${WEB_CI_STX_SOURCE:-}" ]; then set -- "$@" "-DFETCHCONTENT_SOURCE_DIR_GUI_FORMS_STX=$WEB_CI_STX_SOURCE"; fi
    if [ -n "${WEB_CI_STXLIB_SOURCE:-}" ]; then set -- "$@" "-DFETCHCONTENT_SOURCE_DIR_STXLIB=$WEB_CI_STXLIB_SOURCE"; fi
    EMSDK=$emsdk EM_CACHE="$emsdk/cache" cmake -S "$app" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_TOOLCHAIN_FILE="$source_dir/cmake/emscripten.cmake" -DGUI_FORMS_EMSDK="$emsdk" \
        -DRAINSTAR_TOOLKIT_SOURCE_DIR="$source_dir" -DRAINSTAR_SYSTEM_CODECS=OFF \
        -DGUI_FORMS_ENABLE_WEB_HOST=ON -DGUI_FORMS_HOST_TOOLS_DIR="$host_tools" \
        -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache "$@"
fi
EMSDK=$emsdk EM_CACHE="$emsdk/cache" cmake --build "$build" --target "$target" -j "$BUILD_JOBS"
finished=$(clock)

echo "web_warm: key $key; tools $((tools_done - started)) s, app $((finished - tools_done)) s"
echo "$build/site"
