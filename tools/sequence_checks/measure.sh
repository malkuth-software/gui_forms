#!/bin/bash
set -eu
mkdir -p .build/sequences
for intrinsics in 0 1; do
    xcrun clang++ -std=c++20 -O3 -Wall -Wextra -Werror -ffp-contract=off -fno-fast-math \
        -DGUI_FORMS_SEQUENCE_STANDALONE_INTRINSICS="$intrinsics" \
        -Isrc/core/collections tools/sequence_checks/measure.cpp -o ".build/sequences/measure-$intrinsics"
    echo "sequence kernels intrinsics=$intrinsics"
    ".build/sequences/measure-$intrinsics"
done
