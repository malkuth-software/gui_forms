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
miniaudio="$BUILD_DIR/_deps/gui_forms_miniaudio-src"
if [ -f "$miniaudio/miniaudio.h" ]; then
  renderer="$renderer -DFETCHCONTENT_SOURCE_DIR_GUI_FORMS_MINIAUDIO=$PWD/$miniaudio"
fi
# The host's toolchain (tools/toolkit_configure.py toolchain_options):
# cmake/llvm22.cmake, or on Windows the own-runtime MSVC target.
toolchain=$(python gui_forms/tools/toolkit_configure.py toolchain)
# $toolchain and $renderer are word lists, split on purpose.
# shellcheck disable=SC2086
cmake -S gui_forms -B "$BUILD_DIR" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_LIBDIR=lib \
  $toolchain -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
  -DGUI_FORMS_ENABLE_MACOS_HOST="$(on_off MACOS)" \
  -DGUI_FORMS_ENABLE_WINDOWS_HOST="$(on_off WINDOWS)" \
  -DGUI_FORMS_ENABLE_LINUX_HOST="$(on_off LINUX)" \
  $renderer \
  -DGUI_FORMS_TEST_CACHE=ON -DGUI_FORMS_REFERENCE_ARITHMETIC=OFF \
  -DGUI_FORMS_BUILD_AUDIO=ON -DGUI_FORMS_AUDIO_VORBIS_BACKEND=stx \
  -DGUI_FORMS_STX_PACKAGE_DIR="$PWD/.ci/stx-package"
