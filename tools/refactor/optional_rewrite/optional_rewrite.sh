#!/bin/sh
# optional_rewrite: the D15 V1 rewriter (tools/d15_rewrite) with
# std::optional<std::string> turned into stxlib::Optional<gui_forms::String>,
# run over a workspace holding gui_forms and its consumers side by side
# (README.md beside this script; RUN.md for the integration run).
#
#   optional_rewrite.sh plan    <build-dir> <name>   plan one build tree
#   optional_rewrite.sh edits   <build-dir> <name>   its edits, from every plan
#   optional_rewrite.sh dry-run <build-dir>          merged edits as a diff, nothing written
#   optional_rewrite.sh apply   <build-dir>          merged edits written once
#   optional_rewrite.sh check   <build-dir>          after a rebuild: nothing left to change
#
# Environment:
#   OPTIONAL_REWRITE_WORKSPACE  the directory holding the checkouts (required)
#   OPTIONAL_REWRITE_REPOS      the checkouts to rewrite, by directory name
#                               (default: gui_forms gui_forms_tests gui_forms_devkit
#                               plan-paint games books swiftedit pocket_reference;
#                               a name with no directory is skipped)
#   OPTIONAL_REWRITE_PATH_MAPS  FROM=TO pairs, space-separated: an installed GUI.Forms
#                               include directory FROM read as TO (gui_forms/include)
#   OPTIONAL_REWRITE_OUT        plans, edits, residue and the dry-run diff
#                               (default: $OPTIONAL_REWRITE_WORKSPACE/.optional-rewrite)
#   GUI_FORMS_D15_TOOL, GUI_FORMS_D15_LLVM  as for tools/d15_rewrite/run_stage.sh
set -eu

usage() {
    echo "usage: optional_rewrite.sh plan|edits <build-dir> <name> | dry-run|apply|check <build-dir>" >&2
    exit 2
}

[ "$#" -ge 2 ] || usage
command=$1
build_directory=$2
name=${3:-}

workspace=${OPTIONAL_REWRITE_WORKSPACE:?set OPTIONAL_REWRITE_WORKSPACE to the directory holding the checkouts}
workspace=$(CDPATH= cd -- "$workspace" && pwd)
repositories=${OPTIONAL_REWRITE_REPOS:-"gui_forms gui_forms_tests gui_forms_devkit plan-paint games books swiftedit pocket_reference"}
out=${OPTIONAL_REWRITE_OUT:-$workspace/.optional-rewrite}
mkdir -p "$out"

llvm_prefix=${GUI_FORMS_D15_LLVM:-/opt/homebrew/opt/llvm@23}
tool=${GUI_FORMS_D15_TOOL:-$workspace/gui_forms/.build/d15-rewrite/gui_forms_d15_rewrite}
resource_directory=$("$llvm_prefix/bin/clang" -print-resource-dir)
if [ ! -x "$tool" ]; then
    echo "optional_rewrite.sh: build the tool first ($tool; tools/d15_rewrite/README.md)" >&2
    exit 2
fi
if [ ! -f "$build_directory/compile_commands.json" ]; then
    echo "optional_rewrite.sh: $build_directory has no compile_commands.json" >&2
    exit 2
fi

# The fixed arguments: V1 with the membrane's text, the guarded-copy and
# move-only rules, the 13 excluded (the_13.txt), the fixed standard
# boundaries (fixed_boundaries.txt), the workspace as the
# source root, every checkout in scope (minus its build trees and vendored
# code), the installed copies mapped onto the checkout.
tool_directory=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
set -- -p "$build_directory" --source-root "$workspace" --stage V1 \
    --optional-text gui_forms::String --gui-forms-dir gui_forms \
    --guarded-copy --move-only-values --exclude-value-types "$tool_directory/the_13.txt" \
    --fixed-declarations "$tool_directory/fixed_boundaries.txt" \
    "--extra-arg=-resource-dir=$resource_directory"
if [ "$(uname -s)" = Darwin ]; then
    set -- "$@" "--extra-arg=-isysroot$(/usr/bin/xcrun --show-sdk-path)"
fi
for repository in $repositories; do
    [ -d "$workspace/$repository" ] || continue
    set -- "$@" --scope "$repository"
    for skipped in .build build third_party _deps; do
        set -- "$@" --exclude "$repository/$skipped"
    done
done
for map in ${OPTIONAL_REWRITE_PATH_MAPS:-}; do
    set -- "$@" --path-map "$map"
done

# Every plan and every edits file written so far, as repeated options.
inputs() {
    for file in "$out"/*."$1"; do
        [ -f "$file" ] && printf '%s\n' "--$1-input=$file"
    done
    return 0
}

# The tool's check mode exits 1 when files would change: not a failure here.
run_allowing_changes() {
    status=0
    "$tool" "$@" || status=$?
    [ "$status" -le 1 ] || exit "$status"
}

case $command in
    plan)
        [ -n "$name" ] || usage
        "$tool" "$@" --mode plan --plan-output "$out/$name.plan"
        ;;
    edits)
        [ -n "$name" ] || usage
        # shellcheck disable=SC2046
        run_allowing_changes "$@" --mode check $(inputs plan) --edits-output "$out/$name.edits" \
            --residue "$out/$name.residue.txt"
        ;;
    dry-run)
        rm -rf "$out/preview"
        # shellcheck disable=SC2046
        run_allowing_changes "$@" --mode check $(inputs plan) $(inputs edits) --preview-dir "$out/preview" \
            --residue "$out/residue.txt" --report "$out/report.json"
        : > "$out/dry-run.diff"
        if [ -d "$out/preview" ]; then
            (cd "$out/preview" && find . -type f | sed 's|^\./||' | sort) | while IFS= read -r relative; do
                diff -u --label "a/$relative" --label "b/$relative" \
                    "$workspace/$relative" "$out/preview/$relative" >> "$out/dry-run.diff" || true
            done
        fi
        echo "optional_rewrite.sh: dry run: $out/dry-run.diff ($(grep -c '^+++ ' "$out/dry-run.diff" || true) files);" \
            "residue: $out/residue.txt ($(wc -l < "$out/residue.txt" | tr -d ' ') sites)"
        ;;
    apply)
        # shellcheck disable=SC2046
        "$tool" "$@" --mode apply $(inputs plan) $(inputs edits) \
            --residue "$out/residue.txt" --report "$out/report.json"
        echo "optional_rewrite.sh: residue: $out/residue.txt ($(wc -l < "$out/residue.txt" | tr -d ' ') sites)"
        ;;
    check)
        "$tool" "$@" --mode check --residue "$out/check-residue.txt"
        ;;
    *)
        usage
        ;;
esac
