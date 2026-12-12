#!/bin/bash
set -eu
mkdir -p .build/sequences
xcrun clang++ -std=c++20 -O3 -Wall -Wextra -Werror -ffp-contract=off -fno-fast-math \
    -Isrc/core/collections tools/sequence_checks/measure.cpp -o .build/sequences/measure
.build/sequences/measure
