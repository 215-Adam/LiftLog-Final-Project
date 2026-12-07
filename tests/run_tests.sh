#!/usr/bin/env bash
# run_tests.sh - correctness, edge-case and memory checks for LiftLog.
#
# Usage: ./tests/run_tests.sh        (from anywhere; Git Bash on Windows)
# Exits non-zero if any check fails.
set -uo pipefail
cd "$(dirname "$0")/.."

pass=0; fail=0
ok()   { echo "  PASS  $1"; pass=$((pass + 1)); }
bad()  { echo "  FAIL  $1"; fail=$((fail + 1)); }
same() { diff --strip-trailing-cr -q "$1" "$2" > /dev/null; }   # ignore CRLF from Windows stdout

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

echo "Build (gcc -Wall -Wextra, warnings are failures)"
for prog in baseline optimized gen_log; do
    if out=$(gcc -O2 -Wall -Wextra "$prog.c" -o "$tmp/$prog" 2>&1) && [[ -z "$out" ]]; then
        ok "$prog.c compiles with no warnings"
    else
        bad "$prog.c: $out"
    fi
done
gcc -O0 -Wall "optimized.c" -o "$tmp/optimized_O0" 2>/dev/null
B="$tmp/baseline"; O="$tmp/optimized"; O0="$tmp/optimized_O0"

# Every run must free exactly what it allocated.
leak_check() {   # $1 = stderr file, $2 = label
    if grep -Eq 'mallocs=([0-9]+) frees=\1( |$)' "$1"; then ok "$2: mallocs == frees"
    else bad "$2: allocation counts differ: $(cat "$1")"; fi
}

echo "Hand-checked tiny log"
"$B" tests/tiny.csv > "$tmp/b.txt" 2> "$tmp/b.err"
"$O" tests/tiny.csv > "$tmp/o.txt" 2> "$tmp/o.err"
same "$tmp/b.txt" tests/tiny_expected.txt && ok "baseline matches expected" || bad "baseline tiny output"
same "$tmp/o.txt" tests/tiny_expected.txt && ok "optimized matches expected" || bad "optimized tiny output"
leak_check "$tmp/o.err" "optimized tiny"

echo "Edge cases (blank, CRLF, bad dates, bad numbers, limits, no final newline)"
"$O" tests/edge_cases.csv > "$tmp/o.txt" 2> "$tmp/o.err"
"$B" tests/edge_valid_only.csv > "$tmp/b.txt" 2> /dev/null
same "$tmp/o.txt" "$tmp/b.txt" && ok "optimized(edge_cases) == baseline(valid lines only)" || bad "edge-case output differs"
grep -q 'skipped=14 ' "$tmp/o.err" && ok "all 14 malformed lines rejected and counted" || bad "skipped count: $(cat "$tmp/o.err")"
leak_check "$tmp/o.err" "optimized edge cases"

echo "Sparse user ids (id 2147483647 forces the sort strategy)"
"$O" tests/sparse_ids.csv > "$tmp/o.txt" 2> "$tmp/o.err"
same "$tmp/o.txt" tests/sparse_ids_expected.txt && ok "matches hand-checked expected output" || bad "sparse id output"
grep -q 'strategy=sort' "$tmp/o.err" && ok "huge id selects the sort strategy (no 50 GB table)" || bad "strategy: $(cat "$tmp/o.err")"
leak_check "$tmp/o.err" "optimized sparse ids"

echo "Empty and missing files"
"$O" tests/empty.csv > "$tmp/o.txt" 2> "$tmp/o.err"; rc=$?
[[ $rc -eq 0 && ! -s "$tmp/o.txt" ]] && ok "empty file: no output, exit 0" || bad "empty file (exit $rc)"
leak_check "$tmp/o.err" "optimized empty file"
"$O" tests/does_not_exist.csv > /dev/null 2> "$tmp/o.err"; rc=$?
[[ $rc -eq 1 ]] && ok "missing file: error message, exit 1" || bad "missing file (exit $rc)"
"$O" > /dev/null 2>&1; rc=$?
[[ $rc -eq 1 ]] && ok "no arguments: usage message, exit 1" || bad "no arguments (exit $rc)"

echo "Generated log: both strategies and -O0 build agree with the baseline"
"$tmp/gen_log" 200000 10000 "$tmp/log.csv"
"$B" "$tmp/log.csv" > "$tmp/b.txt" 2> /dev/null
for variant in dense sort; do
    LIFTLOG_STRATEGY=$variant "$O" "$tmp/log.csv" > "$tmp/o.txt" 2> "$tmp/o.err"
    cmp -s "$tmp/b.txt" "$tmp/o.txt" && ok "strategy=$variant identical to baseline" || bad "strategy=$variant differs"
    leak_check "$tmp/o.err" "strategy=$variant"
done
"$O0" "$tmp/log.csv" > "$tmp/o.txt" 2> /dev/null
cmp -s "$tmp/b.txt" "$tmp/o.txt" && ok "-O0 build identical to baseline" || bad "-O0 build differs"

echo
echo "$pass passed, $fail failed"
[[ $fail -eq 0 ]]
