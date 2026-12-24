#!/usr/bin/env bash
# Configures the deployment tree (release.yml's deployment job) in $BUILD_DIR:
#   bash gui_forms/tools/configure_deployment.sh <MACOS|WINDOWS|LINUX>
# run from the workspace root (gui_forms/ beside template_harness/), with
# the stx package at .ci/stx-package (restored, or built by this configure).
#
# A deployment build: GUI_FORMS_REFERENCE_ARITHMETIC=OFF, so what ships
# contracts floating point as the compiler chooses (owner, 2026-11-16).
# tools/ci_build.py's reference trees turn it on.
#
# One script for the two jobs that configure this tree: the deployment job,
# and native.yml's deployment compile shards, which compile part of it into
# a compiler cache the deployment job then hits. Their compile commands must
# be the same to the byte, or the shards' entries never match.
set -eu

host="${1:-}"
case "$host" in
  MACOS | WINDOWS | LINUX) ;;
  *)
    echo "configure_deployment.sh: give the host, MACOS, WINDOWS or LINUX (got '$host')" >&2
    exit 2
    ;;
esac
if [ -z "${BUILD_DIR:-}" ]; then
  echo "configure_deployment.sh: BUILD_DIR names no tree" >&2
  exit 2
fi
on_off() {
  if [ "$host" = "$1" ]; then echo ON; else echo OFF; fi
}

renderer="-DGUI_FORMS_ENABLE_SKIA=ON"
# The host's toolchain (tools/toolkit_configure.py toolchain_options):
# cmake/llvm.cmake, or on Windows the own-runtime MSVC target.
toolchain=$(python gui_forms/tools/toolkit_configure.py toolchain)
# A cross build (the macOS build on the Linux build host: tools/macos_cross.py) runs the build-time
# tools of a native build (cmake/HostTools.cmake), whose folders GUI_FORMS_HOST_TOOLS_DIR names. They
# are no part of any compile command, so the shards' entries still match.
host_tools=()
if [ -n "${GUI_FORMS_HOST_TOOLS_DIR:-}" ]; then
  host_tools=("-DGUI_FORMS_HOST_TOOLS_DIR=$GUI_FORMS_HOST_TOOLS_DIR")
fi
# $toolchain and $renderer are word lists, split on purpose.
# shellcheck disable=SC2086
cmake -S gui_forms -B "$BUILD_DIR" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_LIBDIR=lib \
  $toolchain -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
  -DGUI_FORMS_ENABLE_MACOS_HOST="$(on_off MACOS)" \
  -DGUI_FORMS_ENABLE_WINDOWS_HOST="$(on_off WINDOWS)" \
  -DGUI_FORMS_ENABLE_LINUX_HOST="$(on_off LINUX)" \
  $renderer \
  -DGUI_FORMS_TEST_CACHE=ON -DGUI_FORMS_REFERENCE_ARITHMETIC=OFF \
  -DGUI_FORMS_BUILD_AUDIO=ON ${host_tools[@]+"${host_tools[@]}"} \
  -DGUI_FORMS_STX_PACKAGE_DIR="$PWD/.ci/stx-package"
