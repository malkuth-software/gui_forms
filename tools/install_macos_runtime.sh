#!/bin/sh
# Puts the macOS 14 LLVM C++ runtime at PREFIX when PREFIX holds none:
#   sh gui_forms/tools/install_macos_runtime.sh PREFIX WORK
# run from the workspace root (gui_forms/ beside template_harness/). The
# published release template_harness's harness/toolchain.lock pins for
# PREFIX's directory (harness/pinned_runtime.py install: fetched, its
# SHA-256 and payload checked; template_harness docs/runtime-release.md),
# else a build in WORK (harness/build_macos_runtimes.py, about 20 minutes),
# with a warning that the runtime is not pinned. A pin that cannot be used
# (a wrong checksum, another recipe) fails; nothing falls back to a build.
# A harness older than pinned_runtime.py builds, as before.
set -eu
prefix=$1
work=$2
harness=template_harness/harness
python=${PYTHON:-python}
if [ -f "$prefix/runtime-manifest.json" ]; then
    exit 0
fi
if [ -f "$harness/pinned_runtime.py" ]; then
    status=0
    "$python" -B "$harness/pinned_runtime.py" install --directory "$(basename "$prefix")" --prefix "$prefix" || status=$?
    if [ "$status" -eq 0 ]; then
        exit 0
    fi
    # 3: the lock pins no runtime for this directory (pinned_runtime.UNPINNED).
    if [ "$status" -ne 3 ]; then
        exit "$status"
    fi
    echo "::warning::Runtime not pinned: building $(basename "$prefix") (template_harness docs/runtime-release.md)"
fi
"$python" -B "$harness/build_macos_runtimes.py" --work "$work" --prefix "$prefix" --jobs 4
