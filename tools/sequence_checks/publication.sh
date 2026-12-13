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
san="$pinned/stx-package/stx"
"$compiler" -std=c++20 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined,integer -fno-sanitize-recover=all \
    -isysroot "$(xcrun --show-sdk-path)" -DGUI_FORMS_CHECKED_BORROWS=1 -Isrc -Iinclude \
    -I"$san/include" tools/sequence_checks/publication.cpp -L"$pinned" -L"$san/lib" -lgui_forms_core -lgui_forms_memory \
    -lstxlib_algorithms -lstxlib_boundary -lstxlib_state -o .build/sequences/publication-san
.build/sequences/publication-san > .build/sequences/publication-san.csv
"$compiler" -std=c++20 -O3 -DNDEBUG -Wall -Wextra -Werror -ffp-contract=off -fno-fast-math \
    -isysroot "$(xcrun --show-sdk-path)" -DGUI_FORMS_CHECKED_BORROWS=0 -Isrc -Iinclude \
    -I"$prefix/include" tools/sequence_checks/publication.cpp -L"$prefix/lib" \
    -lstxlib_algorithms -lstxlib_boundary -lstxlib_state -o .build/sequences/publication
# New processes expose allocator and code placement variation. Keep each
# process median and its cold allocation trace so that outliers remain visible.
for trial in 1 2 3; do
    .build/sequences/publication > ".build/sequences/publication-$trial.csv"
done
awk 'FNR == 1 && NR != 1 { next } { print $0 "," (NR == 1 ? "trial" : trial) }' \
    trial=1 .build/sequences/publication-1.csv \
    trial=2 .build/sequences/publication-2.csv \
    trial=3 .build/sequences/publication-3.csv > .build/sequences/publication.csv
awk -F, 'NR==1 || ($3 == 65536 && $11 == 1)' .build/sequences/publication.csv
