#!/bin/bash
set -eu
result=$(/opt/homebrew/bin/z3 -T:20 tools/sequence_checks/bounds.smt2)
printf '%s\n' "$result"
test "$result" = "$(printf 'unsat\n%.0s' {1..10})"
for model in window lanes history; do
    expected=5
    if [ "$model" != window ]; then
        expected=3
    fi
    result=$(/opt/homebrew/bin/z3 -T:20 "tools/sequence_checks/$model.smt2")
    printf '%s\n' "$result"
    test "$result" = "$(printf 'unsat\n%.0s' $(seq 1 "$expected"))"
done
