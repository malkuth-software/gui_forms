#!/bin/bash
set -eu
pinned=${1:?Supply the pinned build}
release=${2:?Supply the Release build}
prefix="$release/stx-package/stx"
grep -q '^CMAKE_BUILD_TYPE:STRING=Release' "$release/CMakeCache.txt"
for file in vector.hpp buffer.hpp memory.hpp detail/vocabulary_allocation.hpp; do
    cmp "$prefix/include/stxlib/$file" "$pinned/stx-package/stx/include/stxlib/$file"
done
compiler=$(sed -n 's/^CMAKE_CXX_COMPILER:[^=]*=//p' "$pinned/CMakeCache.txt")
mkdir -p .build/sequences
"$compiler" -std=c++20 -O3 -DNDEBUG -Wall -Wextra -Werror -ffp-contract=off -fno-fast-math \
    -isysroot "$(xcrun --show-sdk-path)" -DGUI_FORMS_CHECKED_BORROWS=0 -Isrc -Iinclude \
    -I"$prefix/include" tools/sequence_checks/compare.cpp -L"$prefix/lib" \
    -lstxlib_algorithms -lstxlib_boundary -lstxlib_state -o .build/sequences/compare
# New processes expose allocator and code placement variation. Keep each
# process median and its quartiles so that outliers remain visible.
for trial in 1 2 3; do
    .build/sequences/compare > ".build/sequences/comparison-$trial.csv"
done
awk 'FNR == 1 && NR != 1 { next } { print $0 "," (NR == 1 ? "trial" : trial) }' \
    trial=1 .build/sequences/comparison-1.csv \
    trial=2 .build/sequences/comparison-2.csv \
    trial=3 .build/sequences/comparison-3.csv > .build/sequences/comparison.csv
awk -F, 'NR==1 || ($2 == 4096 && $10 == 1)' .build/sequences/comparison.csv
