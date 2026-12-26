#!/bin/bash
set -eu
build=${1:?Supply the pinned GUI.Forms sanitizer build directory}
prefix="$build/stx-package/stx"
compiler=$(sed -n 's/^CMAKE_CXX_COMPILER:[^=]*=//p' "$build/CMakeCache.txt")
mkdir -p .build/sequences
for checked in 0 1; do
    "$compiler" -std=c++20 -O2 -Wall -Wextra -Werror -ffp-contract=off -fno-fast-math \
        -isysroot "$(xcrun --show-sdk-path)" -fsanitize=address,undefined -fno-sanitize-recover=all \
        -DGUI_FORMS_CHECKED_BORROWS="$checked" -Isrc -Iinclude -I"$prefix/include" \
        tools/sequence_checks/owners.cpp -L"$build" -L"$prefix/lib" \
        -lgui_forms_core -lgui_forms_memory -lstxlib_algorithms -lstxlib_boundary -lstxlib_state \
        -o ".build/sequences/owners-$checked"
    ".build/sequences/owners-$checked"
done
ulimit -c 0
for mode in edit destroy; do
    log=".build/sequences/$mode.log"
    if .build/sequences/owners-1 "$mode" > "$log" 2>&1; then
        echo "unexpected stale borrow success" >&2
        exit 1
    fi
    case "$mode" in
        edit) grep -F 'after a structural change' "$log" ;;
        destroy) grep -F 'after its owner was destroyed' "$log" ;;
    esac
done
# Verify the real process selector independently of the isolated kernels.
# Each process fixes its level and path on its first SIMD call.
"$compiler" -std=c++20 -O2 -Wall -Wextra -Werror -ffp-contract=off -fno-fast-math \
    -isysroot "$(xcrun --show-sdk-path)" -fsanitize=address,undefined,integer -fno-sanitize-recover=all \
    -Isrc/core/collections -I"$prefix/include" tools/sequence_checks/kernels.cpp -L"$prefix/lib" \
    -lstxlib_algorithms -lstxlib_boundary -lstxlib_state -o .build/sequences/linked
for path in autovectorized intrinsics; do
    STX_SIMD_LEVEL=vector128 STX_SIMD_PATH="$path" .build/sequences/linked "$path"
done
STX_SIMD_LEVEL=scalar STX_SIMD_PATH=intrinsics .build/sequences/linked scalar

for mode in native portable x86; do
    flags=(-fsanitize=address,undefined,integer -fno-sanitize-recover=all)
    case "$mode" in
        portable) flags+=(-U__ARM_NEON) ;;
        x86) flags=(-arch x86_64 -msse2 -mno-avx) ;;
    esac
    for intrinsics in 0 1; do
        if [[ "$mode" == portable && "$intrinsics" == 1 ]]; then continue; fi
        xcrun clang++ -std=c++20 -O2 -Wall -Wextra -Werror -ffp-contract=off -fno-fast-math \
            "${flags[@]}" -DGUI_FORMS_SEQUENCE_STANDALONE_INTRINSICS="$intrinsics" \
            -Isrc/core/collections tools/sequence_checks/kernels.cpp -o ".build/sequences/$mode-$intrinsics"
        ".build/sequences/$mode-$intrinsics"
        echo "$mode intrinsics=$intrinsics passed"
    done
done
"$compiler" -std=c++20 -O2 -Wall -Wextra -Werror -ffp-contract=off -fno-fast-math \
    -isysroot "$(xcrun --show-sdk-path)" -fsanitize=address,undefined,integer -fno-sanitize-recover=all \
    -DGUI_FORMS_CHECKED_BORROWS=1 -Isrc -Iinclude -I"$prefix/include" \
    tools/sequence_checks/stream_tests.cpp -L"$build" -L"$prefix/lib" \
    -lgui_forms_core -lgui_forms_memory -lstxlib_algorithms -lstxlib_boundary -lstxlib_state \
    -o .build/sequences/stream-tests
.build/sequences/stream-tests
echo "stream window and ticket lanes passed"
if .build/sequences/stream-tests stale > .build/sequences/ring-stale.log 2>&1; then
    echo "unexpected stale ring grant success" >&2
    exit 1
fi
grep -F 'after a structural change' .build/sequences/ring-stale.log
"$compiler" -std=c++20 -O2 -Wall -Wextra -Werror -ffp-contract=off -fno-fast-math \
    -isysroot "$(xcrun --show-sdk-path)" -fsanitize=address,undefined -fno-sanitize-recover=all \
    -DGUI_FORMS_CHECKED_BORROWS=1 -Isrc -Iinclude -I"$prefix/include" \
    tools/sequence_checks/console_history.cpp src/controls/automation/console/console_log.cpp \
    -Wl,-dead_strip -L"$build" -L"$prefix/lib" -lgui_forms_core -lgui_forms_memory \
    -lstxlib_algorithms -lstxlib_boundary -lstxlib_state -o .build/sequences/console-history
.build/sequences/console-history
echo "console transcript rollover passed"
