#!/usr/bin/env bash
# Run every tests/NAME.in through ./code and diff against tests/NAME.exp.
# Each .in file starts with the OJ mode line (READER / ANALYZER / EVALUATOR / INTEGRATION).
set -u
cd "$(dirname "$0")/.." || exit 1

if [ ! -x ./code ]; then
    echo "build first: cmake -S . -B build && cmake --build build" >&2
    exit 1
fi

pass=0
fail=0
for input in tests/*.in; do
    name=${input%.in}
    expected="$name.exp"
    [ -f "$expected" ] || continue
    actual=$(mktemp)
    ./code < "$input" > "$actual" 2>&1
    if diff -q "$expected" "$actual" > /dev/null; then
        pass=$((pass + 1))
    else
        echo "FAIL ${name#tests/}"
        diff -u "$expected" "$actual" | head -20
        fail=$((fail + 1))
    fi
    rm -f "$actual"
done

echo "passed $pass, failed $fail"
[ "$fail" -eq 0 ]
