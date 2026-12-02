#!/bin/sh
# Installs a CI profile's Ubuntu packages through template_harness:
# harness/install_linux_ci_packages.sh, whose package sets are the
# [linux_packages.*] tables of projects/gui_forms.toml (harness.lock pins the
# commit). It fails clearly when the harness is not beside this checkout
# (docs/building/template-harness.md). Every GUI.Forms Linux job calls this
# script, as do the commands that name this path (File Manager's among them).
#
# Then LLVM's libc++ 22, libc++abi and libunwind, which every Linux build
# compiles against and links statically (cmake/llvm22.cmake: their .a
# archives; owner decisions, 2026-11-15), and lld-22, the ld.lld every Linux
# build links with (cmake/llvm22.cmake, by path; owner, 2026-11-29), from the
# apt.llvm.org repository the harness script has just added. They are here
# rather than in the harness's package tables until the next harness.lock
# bump moves them there. Like the harness's other apt.llvm.org packages
# they are fetched each run, not kept in the archive cache.
#
#   sh tools/install_linux_ci_packages.sh <profile> <archive-directory>
set -eu

tools=$(cd "$(dirname "$0")" && pwd)
workspace=$(dirname "$(dirname "$tools")")
harness="$workspace/template_harness"
if [ ! -f "$harness/harness/install_linux_ci_packages.sh" ] || [ ! -f "$harness/projects/gui_forms.toml" ]; then
    commit=$(sed -n 's/^commit[[:space:]]*=[[:space:]]*"\([0-9a-f]\{40\}\)".*$/\1/p' "$tools/../harness.lock")
    echo "GUI.Forms: template_harness is not beside this checkout. Expected $harness at commit ${commit:-(unknown)} (gui_forms/harness.lock); docs/building/template-harness.md." >&2
    exit 1
fi
HARNESS_PROJECT=${HARNESS_PROJECT:-$harness/projects/gui_forms.toml}
HARNESS_WORKSPACE=${HARNESS_WORKSPACE:-$workspace}
export HARNESS_PROJECT HARNESS_WORKSPACE

# On a CI runner the Ubuntu mirrors sometimes stall or crawl (gui_forms #501,
# 2026-12-02: one compile shard hung in apt-get update until its job timed
# out at 30 minutes, another fetched 303 MB at 235 kB/s for 21 minutes, an
# exception-graph facts shard spent 18 minutes here). There, apt gives up on
# a silent connection after 20 seconds and retries each download five times,
# and each attempt at the whole installation is bounded (ATTEMPT_SECONDS,
# two attempts): a stalled one is stopped and the next one starts with the
# packages the first one kept. A developer machine runs it once, as before.
attempts=1
limit=""
if [ "${GITHUB_ACTIONS:-}" = true ]; then
    attempts=2
    limit="timeout --kill-after=30 ${ATTEMPT_SECONDS:-540}"
    printf '%s\n' 'Acquire::Retries "5";' 'Acquire::http::Timeout "20";' 'Acquire::https::Timeout "20";' \
        | sudo tee /etc/apt/apt.conf.d/80-gui-forms-ci >/dev/null
fi
attempt=1
while :; do
    status=0
    $limit sh "$harness/harness/install_linux_ci_packages.sh" "$@" &&
        $limit sudo apt-get install -y --no-install-recommends libc++-22-dev libc++abi-22-dev libunwind-22-dev lld-22 ||
        status=$?
    if [ "$status" -eq 0 ]; then
        break
    fi
    if [ "$attempt" -ge "$attempts" ]; then
        echo "GUI.Forms: installing the $1 packages failed (status $status) after $attempt attempts" >&2
        exit "$status"
    fi
    echo "GUI.Forms: installing the $1 packages failed or stalled (status $status); trying again" >&2
    # A stopped attempt can leave dpkg's locks or a half-configured package.
    sudo rm -f /var/lib/dpkg/lock-frontend /var/lib/dpkg/lock /var/lib/apt/lists/lock /var/cache/apt/archives/lock
    sudo dpkg --configure -a || true
    attempt=$((attempt + 1))
done
